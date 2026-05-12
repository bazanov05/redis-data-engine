#include "Database.hpp"

// sets the string value of a hash field
// takes key, field name, and the value to be stored
// returns 1 if field is a new field in the hash and value was set, 0 if field already exists and value was updated
std::size_t Database::hset(const std::string& key, const std::string& field, const std::string value){
    std::lock_guard<std::mutex> lock(this -> db_mutex);
    auto elem = get_valid_item(key);

    // if the hashmap is not found - create a new one
    if(elem == this -> db.end()){
        this -> evict_if_needed();  // check if the limit is reached
        std::unordered_map<std::string, std::string> new_hashmap;
        new_hashmap[field] = value;

        DbValue newValue;
        newValue.value = new_hashmap;
        newValue.type = DataType::Hash;
        newValue.has_expiration = false;
        this -> update_last_accessed_time(newValue);

        this -> db[key] = newValue;

        this -> is_dirty++;

        return 1;
    }

    // if at a key is not a hashmap - throw invalid_argument error
    if(elem -> second.type != DataType::Hash){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    // otherwise get the hashamp and add value to a field
    this -> update_last_accessed_time(elem -> second);
    auto& hash = std::get<std::unordered_map<std::string, std::string>>(this -> db[key].value);
    bool is_new_field = (hash.find(field) == hash.end());
    hash[field] = value;

    this -> is_dirty++;

    return is_new_field ? 1 : 0;
}

// returns the value associated with field in the hash stored at key
// takes key and field name
// returns the value of the field, or an empty string if key or field does not exist
// throws invalid_argument if key exists but is not a hash
std::string Database::hget(const std::string& key, const std::string& field){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);
    if(elem == this -> db.end()){
        return "";
    }

    if(elem -> second.type != DataType::Hash){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    this -> update_last_accessed_time(elem -> second);
    auto& hash = std::get<std::unordered_map<std::string, std::string>>(this -> db[key].value);
    auto it = hash.find(field);

    // if field is found - return the value at it, otherwise - empty string
    return (it != hash.end()) ? it -> second : "";
}

// removes the specified field from the hash stored at key
// takes key and field name to be deleted
// returns true if field was present and removed, false if key or field not found
// removes the entire key from database if hash becomes empty after deletion
// throws invalid_argument if key is not a hash
bool Database::hdel(const std::string& key, const std::string& field){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);
    if(elem == this -> db.end()){
        return false;
    }

    if(elem -> second.type != DataType::Hash){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    auto& hash = std::get<std::unordered_map<std::string, std::string>>(this -> db[key].value);

    // erase() returns the num of deleted keys - so 1 or 0 which is ideal for bool type
    bool is_deleted =  hash.erase(field);

    this -> is_dirty++;

    // if after the deleting the field hash becomes empty - delete this key form db
    if(hash.empty()){
        this -> db.erase(elem);
    }
    else{
        this -> update_last_accessed_time(elem -> second);
    }

    return is_deleted;
}

// returns all fields and values of the hash stored at key
// takes key
// returns a vector of pairs containing field-value mappings, or an empty vector if key does not exist
// throws invalid_argument if key exists but is not a hash
std::vector<std::pair<std::string, std::string>> Database::hgetall(const std::string& key){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);
    if(elem == this -> db.end()){
        return {};
    }

    if(elem -> second.type != DataType::Hash){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    this -> update_last_accessed_time(elem -> second);
    auto& hashmap = std::get<std::unordered_map<std::string, std::string>>(elem -> second.value);
    std::vector<std::pair<std::string, std::string>> all_elements;
    all_elements.reserve(hashmap.size());

    for(const auto& it : hashmap){
        all_elements.push_back(it);
    }

    return all_elements;
}

// checks if a hash field exists
// takes key and field name
// returns true if hash contains the field, false if key or field does not exist
// throws invalid_argument if key exists but is not a hash
bool Database::hexists(const std::string& key, const std::string& field){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);
    if(elem == this -> db.end()){
        return false;
    }

    if(elem -> second.type != DataType::Hash){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    this -> update_last_accessed_time(elem -> second);
    auto& hashmap = std::get<std::unordered_map<std::string, std::string>>(elem -> second.value);

    return hashmap.find(field) != hashmap.end();
}

// returns the number of fields contained in the hash stored at key
// takes key
// returns the number of fields, or 0 if key does not exist
// throws invalid_argument if key exists but is not a hash
long long Database::hlen(const std::string& key){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);
    if(elem == this -> db.end()){
        return 0;   // it the key does not exist - return 0
    }

    if(elem -> second.type != DataType::Hash){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    this -> update_last_accessed_time(elem -> second);
    auto& hashmap = std::get<std::unordered_map<std::string, std::string>>(elem -> second.value);

    return hashmap.size();
}

// increments the number stored at field in the hash stored at key by increment
// takes key, field name, and the increment value
// returns the value of the field after the increment
// creates key and hash if they don't exist; treats non-existent fields as 0
// throws invalid_argument if key exists but is not a hash
// throws runtime_error if the field value is not a valid integer
long long Database::hincrby(const std::string& key, const std::string& field, const long long increment){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);

    // it the key does not exist - add a new hashmap at it with the field with value of increment
    if(elem == this -> db.end()){
        this -> evict_if_needed();  // check if the limit is reached
        std::unordered_map<std::string, std::string> new_hash;
        new_hash[field] = std::to_string(increment);

        DbValue newValue;
        newValue.value = new_hash;
        newValue.type = DataType::Hash;
        this -> update_last_accessed_time(newValue);

        this->db[key] = newValue;

        this -> is_dirty++;

        return increment;
    }

    // if at the key is not hashmap - raise error
    if(elem -> second.type != DataType::Hash){
        throw std::invalid_argument("WRONGTYPE");
    }

    auto& hashmap = std::get<std::unordered_map<std::string, std::string>>(elem -> second.value);
    auto it = hashmap.find(field);

    long long current_val = 0;
    if(it != hashmap.end()){
        try {
            current_val = std::stoll(it->second);
        } catch (...) {
            throw std::runtime_error("ERR hash value is not an integer");
        }
    }

    current_val += increment;
    hashmap[field] = std::to_string(current_val);
    this -> is_dirty++;
    this -> update_last_accessed_time(elem -> second);

    return current_val;
}