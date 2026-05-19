#include "Database.hpp"

// sets a new value, which is string
// for the key and clears any existing expiration time (TTL)
void Database::set(const std::string& key, const std::string& value) {
    // tool which closes the lock
    // prevents deadlocks as it is destroyed even in exceptions
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    this -> evict_if_needed();  // check if the limit is reached
    DbValue newValue;
    newValue.value = value;
    newValue.type = DataType::String;   // it must have DataType::
    newValue.has_expiration = false;
    this -> update_last_accessed_time(newValue);

    this -> is_dirty++;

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
            this -> update_last_accessed_time(item -> second);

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
        this -> evict_if_needed();  // check if the limit is reached

        DbValue newValue;
        newValue.value = "1";
        newValue.type = DataType::String;   // it must have DataType::
        newValue.has_expiration = false;
        this -> update_last_accessed_time(newValue);

        this->db[key] = newValue;

        this -> is_dirty++;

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

        this -> is_dirty++;
        this -> update_last_accessed_time(elem -> second);

        return elem_value;
    }
    catch (const std::exception&) {
        throw std::runtime_error("not an int");
    }
}

// sets multiple key-value pairs in the database as strings
// for each key, any existing expiration time (TTL) is cleared
// if a key already exists, its value is overwritten regardless of its previous data type
// ensures the database does not exceed MAX_KEYS by calling eviction logic before adding new keys
// updates the last accessed time for every newly created or modified key to support LRU
void Database::mset(const std::vector<std::string>& keys, const std::size_t start_index){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    for(std::size_t i = start_index; i < keys.size() - 1; i+=2){
        this -> evict_if_needed();  // check if the limit is reached

        DbValue newValue;
        newValue.value = keys[i + 1];
        newValue.type = DataType::String;
        newValue.has_expiration = false;
        this -> update_last_accessed_time(newValue);

        this -> db[keys[i]] = newValue;

    }

    this -> is_dirty++;

}

// returns values for multiple string keys in one operation using std::optional to represent existence
// uses lazy deletion via get_valid_item to handle expired keys
// if a key does not exist or holds a non-string type, adds std::nullopt to results
// if a key is valid, wraps its string value in std::optional to differentiate from non-existent states
// updates last_accessed timestamp for each retrieved string key to maintain LRU accuracy
// ensures atomic read by locking the database for the entire duration of the loop
std::vector<std::optional<std::string>> Database::mget(const std::vector<std::string>& keys, const std::size_t start_index = 1){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    std::vector<std::optional<std::string>> values;
    values.reserve(keys.size() - start_index);

    for(std::size_t i = start_index; i < keys.size(); i++){
        auto elem = get_valid_item(keys[i]);

        // if the key is not found return null
        if(elem == this -> db.end()){
            values.push_back(std::nullopt);
            continue;
        }

        // if data type is not string add null
        if(elem -> second.type != DataType::String){
            values.push_back(std::nullopt);
            continue;
        }

        // get string from std::variant
        auto& str = std::get<std::string>(elem -> second.value);
        values.push_back(str);
        update_last_accessed_time(elem -> second);  // update last accessed time if the key is found and is str
    }

    return values;
}