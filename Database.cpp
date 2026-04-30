#include "Database.hpp"

// returns an iterator to the element if it exists and is not expired
// if the key has expired, it is erased and returns db.end()
std::unordered_map<std::string, DbValue>::iterator Database::get_valid_item(const std::string& key) {
    auto it = this->db.find(key);
    if (it != this->db.end() && it -> second.has_expiration && it -> second.expires_at <= std::chrono::steady_clock::now()) {
        this -> db.erase(it);
        return this -> db.end();
    }
    return it;
}

// Sets a new value, which is string
// for the key and clears any existing expiration time (TTL)
void Database::set(const std::string& key, const std::string& value) {
    // tool which closes the lock
    // prevents deadlocks as it is destroyed even in exceptions
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    DbValue newValue;
    newValue.value = value;
    newValue.type = DataType::String;   // it must have DataType::
    newValue.has_expiration = false;

    // Overwriting with a new DbValue ensures that has_expiration resets to false
    this->db[key] = newValue;
}

// Retrieves the value for a given key if it exists and hasn't expired.
// If the key has expired, it is erased from the database.
// If requested key contains not string - the exception is thrown
// Returns the value string, or an empty string if not found or expired.
std::string Database::get(const std::string& key){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto item = this->get_valid_item(key);

    // If the iterator hasn't reached the end of the map, it means it found a key
    if(item != this -> db.end()){
        if(item -> second.type == DataType::String){
            // we need to get string from our variant
            //  because our function expects to return the string
            return std::get<std::string>(item -> second.value);
        }
        else{
            throw std::invalid_argument("Operation against a key holding the wrong kind of value");
        }
    }
    return "";
}

// returns 1, if the key was deleted, otherwise - 0
bool Database::del(const std::string& key){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    // erase() returns the num of keys, which were erased
    bool is_erased = this -> db.erase(key);

    return is_erased;
}

// Returns true if the key exists and has not expired.
// Performs lazy expiration: if a key is found but expired, it is erased.
bool Database::exists(const std::string& key){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto item = this->get_valid_item(key);

    // check if the key is in db
    if(item != db.end()){
        return true;
    }
    return false;
}

// if the key is not in db - adds it to db with value of 1
// if the key is in db and has expired - adds it to db with val of 1 and without expiration time
// if value in the key is not string - raises invalid_argument exception
// otherwise tries to convert value to long long and increments it
// otherwise throws runtime_error if value is not convertable
long long Database::incr(const std::string& key){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = this->get_valid_item(key);

    // if key was not found or was erased - add it to db with value 1 and with no exparation time
    if(elem == this -> db.end()){
        DbValue newValue;
        newValue.value = "1";
        newValue.type = DataType::String;   // it must have DataType::
        newValue.has_expiration = false;

        this->db[key] = newValue;

        return 1;
    }

    // if we have not str under this key - throw invalid_argument error
    if(elem -> second.type != DataType::String){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    try{
        // try to convert value to long long
        long long elem_value = std::stoll(std::get<std::string>(elem -> second.value));
        elem_value++;   // increment it

        // set a new value but save the ttl
        elem -> second.value = std::to_string(elem_value);
        return elem_value;
    }
    catch (const std::exception&) {
        throw std::runtime_error("not an int");
    }
}

// returns a vector containing all keys present in the database
// removes expired keys during iteration
std::vector<std::string> Database::keys(void){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    std::vector<std::string> result;

    // reserve as much space as there is in db
    result.reserve(this -> db.size());

    auto elem = this -> db.begin();

    while(elem != this -> db.end()){
        if(elem -> second.has_expiration && elem -> second.expires_at <= std::chrono::steady_clock::now()){
            // erase returns the iterator to the next element
            elem = this -> db.erase(elem);
        }
        else{
            result.push_back(elem -> first);
            elem++;
        }
    }

    return result;
}

// returns the remaining time to live (TTL) of a key in seconds.
// returns "-2" if the key does not exist or has expired (lazy deletion).
// returns "-1" if the key exists but has no associated expiration time.
// otherwise, returns the number of seconds until the key expires.
std::string Database::ttl(const std::string& key){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = this->get_valid_item(key);

    // if the key is not found or expired - return "-2"
    if(elem == this -> db.end()){
        return "-2";
    }

    if(elem -> second.has_expiration){
        auto now = std::chrono::steady_clock::now();
        auto duration = elem -> second.expires_at - now;
        auto seconds = std::chrono::duration_cast<std::chrono::seconds>(duration).count();

        return std::to_string(seconds); // return remaining time
    }

    return "-1";    // return "-1" if the key has no expiration time
}

// sets a time to live (TTL) for a specific key
// if the key exists and is not expired, sets the expiration time and returns true
// if the key does not exist or has already expired, returns false
bool Database::expire(const std::string& key, long long seconds){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = this->get_valid_item(key);

    if(elem == this -> db.end()) return false;

    elem -> second.has_expiration = true;
    elem -> second.expires_at = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);

    return true;
}

Database::Database(void){
    this -> background_thread = std::thread(&Database::background_cleanup, this);
    this -> current_bucket = 0;     // begin to clean from bucker nr 0
}

Database::~Database(void){
    this -> should_stop = true; // sygnal for thread to stop

    // if thread was activated and still lives in memory
    // wait until it ends his loop and destroy it
    if(this->background_thread.joinable()){

        // wait for background thread to end his loop
        this->background_thread.join();
    }
}

// runs in the background to find and delete expired keys
// checks the database in small pieces called "buckets" to keep the program stable
// wakes up every 100ms and checks up to 20 keys while the database is locked
// if it finds many expired keys (more than 5 out of 20), it starts again immediately to clean faster
// remembers where it finished so it can scan the entire database over time
// stops automatically when the program is closing
void Database::background_cleanup(void){
    while(!this -> should_stop){
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::size_t number_of_keys_to_check = 0;
        std::size_t limit_of_expired_keys = 0;
        std::size_t expired_count = 0;  // count of current expired keys
        std::size_t keys_checked = 0;   // count of checked keys

        do{

            std::lock_guard<std::mutex> lock(this -> db_mutex);     // block the db

            std::vector<std::string> keys_to_delete;    // vector of keys to delete

            // if our db contains less than 20 keys - we will check whole map
            number_of_keys_to_check = std::min<std::size_t>(20, this->db.size());

             // 25% - is the limit for the num of expired keys from selected ones
            limit_of_expired_keys = number_of_keys_to_check / 4;

            if(number_of_keys_to_check == 0) break;     // no point to run a loop if the db is empty

            expired_count = 0;  // reset the count if the loop has repeated
            keys_checked = 0;   // reset the count for checked keys

            // reset the current bucket if we reached the end of our hash map
            if(this -> current_bucket >= this -> db.bucket_count()){
                this -> current_bucket = 0;
            }

            auto last_it = this -> db.begin(this -> current_bucket);

            while(keys_checked < number_of_keys_to_check){

                // if we reached the end of current bucket - increase it or
                // reset if we also have reached the end of hash map
                // also omit this loop to avoid the situation when the next bucket is empty as well
                if(last_it == this -> db.end(this -> current_bucket)){
                    if(this -> current_bucket < this -> db.bucket_count() - 1){
                        this -> current_bucket++;
                    }
                    else{
                        this -> current_bucket = 0;
                    }

                    last_it = this->db.begin(this->current_bucket);
                    continue;
                }

                // if the current key has expired:
                // increase the num of expired keys
                // and add the key to the vector of expired keys
                if(last_it -> second.has_expiration && last_it -> second.expires_at <= std::chrono::steady_clock::now()){
                    expired_count++;
                    keys_to_delete.push_back(last_it -> first);
                }

                last_it++;
                keys_checked++;


                // if during the loop our db is about to be deleted - stop the loop
                if(this -> should_stop) break;
            }

            // delete the expired keys
            for(const std::string& key : keys_to_delete){
                this -> db.erase(key);
            }

        }while(expired_count >= limit_of_expired_keys);
    }
}

// internal helper function to handle push operations
// takes key, value, and a boolean flag indicating if we should push front (true) or back (false)
// returns the size of the deque after the push
std::size_t Database::push_internal(const std::string& key, const std::string& value, bool is_left) {
    auto elem = this -> get_valid_item(key);

    // if the key was erased or was not found - set new deque and return 1
    if (elem == this -> db.end()) {
        std::deque<std::string> new_deque;
        if (is_left) {
            new_deque.push_front(value);
        } else {
            new_deque.push_back(value);
        }

        DbValue newValue;
        newValue.value = new_deque;
        newValue.type = DataType::List;
        newValue.has_expiration = false;

        this -> db[key] = newValue;
        return 1;
    }

    // if a value is not a deque - throw exception
    if (elem -> second.type != DataType::List) {
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    // otherwise get the value and push the new element to it
    auto& deq = std::get<std::deque<std::string>>(elem->second.value);
    if (is_left) {
        deq.push_front(value);
    } else {
        deq.push_back(value);
    }

    return deq.size();
}

// Pushes a value to the front of a list (deque)
// If the key is not found or has expired - creates a new deque with given value and returns 1
// If the key exists but is not a deque - raises an invalid_argument exception
// Otherwise, adds the value to the front and returns the current size of the deque
std::size_t Database::lpush(const std::string& key, const std::string& value){
    std::lock_guard<std::mutex> lock(this -> db_mutex);
    return this -> push_internal(key, value, true);
}

// Pushes a value to the end of a list (deque)
// If the key is not found or has expired - creates a new deque with given value and returns 1
// If the key exists but is not a deque - raises an invalid_argument exception
// Otherwise, adds the value to the end and returns the current size of the deque
std::size_t Database::rpush(const std::string& key, const std::string& value){
    std::lock_guard<std::mutex> lock(this -> db_mutex);
    return this -> push_internal(key, value, false);
}

// recieves a key and returns the length of a deque
// if the key is not found - returns 0
// if the value is not deque - throws invalid_argument exception
//  otherwise returns the lenth of a deque
std::size_t Database::llen(const std::string& key){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);

    if(elem == this -> db.end()){
        return 0;
    }

    if(elem -> second.type != DataType::List){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    return std::get<std::deque<std::string>>(elem -> second.value).size();
}

// helper to handle pop operations from either end of a list
// if key is found and is a list, returns the popped value
// if the list becomes empty after pop, erases the key from db
// returns empty string if key is not found or has expired
std::string Database::pop_internal(const std::string& key, bool is_left) {
    // no lock_guard here, mutex is already locked by the calling public method
    auto elem = this->get_valid_item(key);

    if (elem == this->db.end()) {
        return "";
    }

    if (elem->second.type != DataType::List) {
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    auto& deq = std::get<std::deque<std::string>>(elem->second.value);
    std::string value;

    if (is_left) {
        value = deq.front();
        deq.pop_front();
    } else {
        value = deq.back();
        deq.pop_back();
    }

    // clean up: if the list is empty, the key should be removed
    if (deq.empty()) {
        this->db.erase(elem);
    }

    return value;
}

// removes and returns the first element of a list
// returns empty string if the key does not exist or has expired
std::string Database::lpop(const std::string& key){
    std::lock_guard<std::mutex> lock(this->db_mutex);
    return this->pop_internal(key, true);
}

// removes and returns the last element of a list
// returns empty string if the key does not exist or has expired
std::string Database::rpop(const std::string& key){
    std::lock_guard<std::mutex> lock(this->db_mutex);
    return this->pop_internal(key, false);
}

// Returns the element at the specified index in a list
// Supports negative indexing: -1 is the last element, -2 is the second to last, etc.
// If the key is not found, has expired, or the index is out of range - returns an empty string
// Throws invalid_argument if the key exists but is not a list
std::string Database::lindex(const std::string& key, long long& index){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);

    if(elem == this -> db.end()){
        return "";
    }

    if (elem->second.type != DataType::List) {
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    auto& deq = std::get<std::deque<std::string>>(elem -> second.value);
    long long size = static_cast<long long>(deq.size());

    // handle negative index
    if(index < 0){
        index += size;
    }

    // check if index is still out of bounds after adjustment
    if(index >= size || index < 0){
        return "";
    }

    return deq[index];
}