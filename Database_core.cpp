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
        this -> update_last_accessed_time(item -> second);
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

    this -> update_last_accessed_time(elem -> second);
    elem -> second.has_expiration = true;
    elem -> second.expires_at = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    this -> is_dirty++;

    return true;
}

Database::Database(void): should_stop(false), current_bucket(0), is_dirty(0) {
    this -> read_from_file();   // reconstruct database from dysk to RAM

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

// locks the database and saves the entire state to a binary file named "database.rdb"
// serializes keys, types, and expiration metadata along with the actual values
// uses specific logic for strings, lists, and hashes to ensure data integrity
// intended for periodic snapshots and final saving during shutdown
void Database::save_to_file(void){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    // binary for saving in binary form and trunc for reseting the file before saving
    std::ofstream ofs("database.rdb", std::ios::binary | std::ios::trunc);

    if(!ofs.is_open()) return;

    for(const auto& [key, dbVal] : this -> db){
        std::size_t key_len = key.size();

        // reinterpret_cast does not change the data type, but gives the char pointer to it
        ofs.write(reinterpret_cast<const char*>(&key_len), sizeof(key_len));
        ofs.write(key.data(), key_len);

        // static_cast converts values from our enum to int based on their indexes
        int data_type = static_cast<int>(dbVal.type);
        ofs.write(reinterpret_cast<const char*>(&data_type), sizeof(data_type));

        bool has_exp = dbVal.has_expiration;
        ofs.write(reinterpret_cast<const char*>(&has_exp), sizeof(has_exp));

        // if key has expiration time - save it
        if(has_exp){
            auto now = std::chrono::steady_clock::now();
            auto duration = dbVal.expires_at - now;

            // use duration_cast to convert steady_clock obj to long long
            long long time_left = std::chrono::duration_cast<std::chrono::seconds>(duration).count();
            ofs.write(reinterpret_cast<const char*>(&time_left), sizeof(time_left));
        }

        switch (dbVal.type)
        {
        case DataType::String : {
            auto& str = std::get<std::string>(dbVal.value);     // get string from value
            std::size_t str_len = str.size();
            ofs.write(reinterpret_cast<const char*>(&str_len), sizeof(str_len));
            ofs.write(str.data(), str_len);

            break;
        }
        case DataType::List : {
            auto& deq = std::get<std::deque<std::string>>(dbVal.value);     // get deque from value
            std::size_t deq_len = deq.size();
            ofs.write(reinterpret_cast<const char*>(&deq_len), sizeof(deq_len));

            for(const auto& val : deq){
                std::size_t val_len = val.size();
                ofs.write(reinterpret_cast<const char*>(&val_len), sizeof(val_len));
                ofs.write(val.data(), val_len);
            }

            break;
        }
        case DataType::Hash: {
            // get hashmap from value
            const auto& hash = std::get<std::unordered_map<std::string, std::string>>(dbVal.value);
            std::size_t hash_size = hash.size();
            ofs.write(reinterpret_cast<const char*>(&hash_size), sizeof(hash_size));

            for (const auto& [field, val] : hash) {
                // write field length and field data
                std::size_t f_len = field.size();
                ofs.write(reinterpret_cast<const char*>(&f_len), sizeof(f_len));
                ofs.write(field.data(), f_len);

                // write value length and value data
                std::size_t v_len = val.size();
                ofs.write(reinterpret_cast<const char*>(&v_len), sizeof(v_len));
                ofs.write(val.data(), v_len);
            }

            break;
        }
        default:
            break;
        }
    }

    this -> is_dirty = 0;
    ofs.close();
}

// opens "database.rdb" and reconstructs the database state in RAM
// reads keys and values sequentially using the same binary format as save_to_file
// restores expiration points by adding saved offsets to the current steady_clock
// populates the internal map before background threads start processing
void Database::read_from_file(void){
    std::ifstream ifs("database.rdb", std::ios::binary);

    if(!ifs.is_open()){
        return;
    }

    std::size_t key_size;

    // read as long as there is a key_size in the binary file
    while (ifs.read(reinterpret_cast<char*>(&key_size), sizeof(key_size))){
        DbValue dbVal;

        std::string key;
        key.resize(key_size);   // to reserve exasct amount of bytes in memory
        ifs.read(reinterpret_cast<char*>(&key[0]), key_size);

        int data_type;
        ifs.read(reinterpret_cast<char*>(&data_type), sizeof(data_type));

        bool has_exp;
        ifs.read(reinterpret_cast<char*>(&has_exp), sizeof(has_exp));
        dbVal.has_expiration = has_exp;

        long long time_left = -1;

        // if key has expiration - recreate it using now()
        if(has_exp){
            ifs.read(reinterpret_cast<char*>(&time_left), sizeof(time_left));
            dbVal.expires_at = std::chrono::steady_clock::now() + std::chrono::seconds(time_left);
        }

        // 0 - string, 1 - list, 2 - hashmap , as it was in enum class
        switch (data_type){
        case 0: {
            std::size_t str_len;
            ifs.read(reinterpret_cast<char *>(&str_len), sizeof(str_len));
            std::string str;
            str.resize(str_len);
            ifs.read(reinterpret_cast<char*>(&str[0]), str_len);
            dbVal.type = DataType::String;
            dbVal.value = str;

            break;
        }
        case 1: {
            std::size_t deq_size;
            ifs.read(reinterpret_cast<char*>(&deq_size), sizeof(deq_size));
            std::deque<std::string> deq;
            for(std::size_t i = 0; i < deq_size; i++){
                std::size_t str_len;
                ifs.read(reinterpret_cast<char *>(&str_len), sizeof(str_len));
                std::string str;
                str.resize(str_len);
                ifs.read(reinterpret_cast<char*>(&str[0]), str_len);
                deq.push_back(str);
            }

            dbVal.type = DataType::List;
            dbVal.value = deq;

            break;
        }

        case 2: {
            std::size_t hashmap_size;
            ifs.read(reinterpret_cast<char*>(&hashmap_size), sizeof(hashmap_size));
            std::unordered_map<std::string, std::string> hashmap;
            for(std::size_t i = 0; i < hashmap_size; i++){
                std::size_t f_len;
                ifs.read(reinterpret_cast<char *>(&f_len), sizeof(f_len));
                std::string field;
                field.resize(f_len);
                ifs.read(reinterpret_cast<char*>(&field[0]), f_len);

                std::size_t val_len;
                ifs.read(reinterpret_cast<char *>(&val_len), sizeof(val_len));
                std::string val;
                val.resize(val_len);
                ifs.read(reinterpret_cast<char*>(&val[0]), val_len);

                hashmap[field] = val;
            }

            dbVal.type = DataType::Hash;
            dbVal.value = hashmap;

            break;
        }
        default:
            break;
        }

        this -> db[key] = dbVal;
    }

}

// manually triggers an immediate database snapshot to "database.rdb"
// locks the database to ensure a consistent point-in-time state
// intended for administrative use or forcing persistence between auto-save intervals
void Database::save(void){
    this -> save_to_file();
}

// returns the total number of keys currently stored in db
std::size_t Database::size(void){
    std::lock_guard<std::mutex> lock(this->db_mutex);
    return this->db.size();
}

// removes all keys from the database and increments the dirty flag
void Database::flush(void){
    std::lock_guard<std::mutex> lock(this->db_mutex);
    this->db.clear();
    this->is_dirty++;
}

// private helper function
// which resets the accessed time to key in operations which change or use the key
void Database::update_last_accessed_time(DbValue& key){
    key.last_accessed = std::chrono::steady_clock::now();
}

// prevents database memory exhaustion by evicting the oldest sampled key when MAX_KEYS is reached
// implements an approximated LRU strategy by sampling KEYS_TO_CHECK elements from hash map buckets
// iterates through buckets using current_bucket to avoid full-scan performance hits
// identifies the candidate with the minimum last_accessed timestamp and removes it from memory
void Database::evict_if_needed(void){
    // if the limit is not reached - leave the function
    if(this -> db.size() < this -> MAX_KEYS){
        return;
    }

    // reset current_bucket if the end of db is reached
    if(this -> current_bucket >= this -> db.bucket_count()){
        this -> current_bucket = 0;
    }

    std::chrono::steady_clock::time_point min_time = std::chrono::steady_clock::time_point::max();
    std::string key_to_delete = "";
    std::size_t keys_checked = 0;
    auto last_it = this -> db.begin(this -> current_bucket);

    while(keys_checked < this -> KEYS_TO_CHECK){
        // if we have reached the end of current bucket - check if it was the last bucker in db
        // if yes - reset it to 0
        // otherwise - increment it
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

        if(last_it -> second.last_accessed < min_time){
            min_time = last_it -> second.last_accessed;
            key_to_delete = last_it -> first;
        }

        keys_checked++;
        last_it++;
    }

    // it is actually almost imposible because this function is called when db has >= 1000 keys
    // but still check the condition when the min key was not found
    if(!key_to_delete.empty()){
    this -> db.erase(key_to_delete);
    this -> is_dirty++;
    }

}

// returns the string representation of the data type stored at key
// uses lazy deletion via get_valid_item to handle expired keys
// returns "none" if the key does not exist or has expired
// updates the last_accessed timestamp to keep the key alive in LRU eviction
std::string Database::type(const std::string& key){
    std::lock_guard<std::mutex> lock(this->db_mutex);

    auto elem = get_valid_item(key);

    // if key is not found return "none"
    if(elem == this -> db.end()){
        return "none";
    }

    // if the key exists - update his last access time
    update_last_accessed_time(elem -> second);

    // return key's data type
    switch (elem -> second.type)
    {
    case DataType::String:
        return "string";
    case DataType::List:
        return "list";
    case DataType::Hash:
        return "hash";
    default:
        return "none";
    }
}