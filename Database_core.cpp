#include "Database.hpp"

// returns an iterator to the element if it exists and is not expired
// if the key has expired, it is erased and returns db.end()
std::unordered_map<std::string, DbValue>::iterator Database::get_valid_item(const std::string& key) {
    auto it = this->db.find(key);
    if (it != this->db.end() && it -> second.has_expiration && it -> second.expires_at <= std::chrono::steady_clock::now()) {
        this -> db.erase(it);
        this -> is_dirty++;
        return this -> db.end();
    }
    return it;
}

// returns 1, if the key was deleted, otherwise - 0
bool Database::del(const std::string& key){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    // erase() returns the num of keys, which were erased
    bool is_erased = this -> db.erase(key);
    this -> is_dirty++;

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
            this -> is_dirty++;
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
    this -> is_dirty++;

    return true;
}

Database::Database(void): should_stop(false), current_bucket(0), is_dirty(0) {
    this -> background_thread = std::thread(&Database::background_cleanup, this);
    this -> save_db_to_binary_file = std::thread(&Database::background_save, this);
}

Database::~Database(void){
    this -> should_stop = true; // sygnal for thread to stop

    // if thread was activated and still lives in memory
    // wait until it ends his loop and destroy it
    if(this->background_thread.joinable()){

        // wait for background thread to end his loop
        this->background_thread.join();
    }

    if(this -> save_db_to_binary_file.joinable()){
        this -> save_db_to_binary_file.join();
    }

    // final saving before stopping the server
    this -> save_to_file();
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
                this -> is_dirty++;
            }

        }while(expired_count >= limit_of_expired_keys);
    }
}

// background thread loop that periodically saves database state to disk
// wakes up every 60 seconds to check for unsaved changes (is_dirty)
// executes save_to_file() and resets is_dirty flag if changes are detected
// exits when should_stop signal is received
void Database::background_save(void){
    while(!should_stop){
        std::this_thread::sleep_for(std::chrono::seconds(60));
        if(this -> is_dirty > 0){
            this -> save_to_file();
            this -> is_dirty = 0;
        }
    }
}