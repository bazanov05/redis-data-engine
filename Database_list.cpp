#include "Database.hpp"

// internal helper function to handle push operations
// takes key, value, and a boolean flag indicating if we should push front (true) or back (false)
// returns the size of the deque after the push
std::size_t Database::push_internal(const std::string& key, const std::string& value, bool is_left) {
    auto elem = this -> get_valid_item(key);

    // if the key was erased or was not found - set new deque and return 1
    if (elem == this -> db.end()) {
        this -> evict_if_needed();  // check if the limit is reached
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
        this -> update_last_accessed_time(newValue);

        this -> db[key] = newValue;

        this -> is_dirty++;

        return 1;
    }

    // if a value is not a deque - throw exception
    if (elem -> second.type != DataType::List) {
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    // otherwise get the value and push the new element to it
    auto& deq = std::get<std::deque<std::string>>(elem->second.value);
    this -> update_last_accessed_time(elem -> second);
    if (is_left) {
        deq.push_front(value);
    } else {
        deq.push_back(value);
    }

    this -> is_dirty++;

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
    this -> update_last_accessed_time(elem -> second);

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

    this -> is_dirty++;
    this -> update_last_accessed_time(elem -> second);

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
std::string Database::lindex(const std::string& key, long long index){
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

    this -> update_last_accessed_time(elem -> second);
    return deq[index];
}

// Returns a range of elements from the list stored at key
// Indices are zero-based, supporting negative offsets (e.g., -1 is last element)
// The range is inclusive: both start and end elements are included
// Out of range indices are clamped to the list boundaries
// Throws invalid_argument if the key exists but is not a list
std::vector<std::string> Database::lrange(const std::string& key, long long start, long long end){
    std::lock_guard<std::mutex> lock(this -> db_mutex);
    std::vector<std::string> result;

    auto elem = get_valid_item(key);
    if(elem == this -> db.end()){
        return result;
    }

    if(elem -> second.type != DataType::List){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    auto& deq = std::get<std::deque<std::string>>(elem -> second.value);
    long long size = static_cast<long long>(deq.size());

    // handle negative indices
    if(start < 0) start += size;
    if(end < 0) end += size;

    // clamping
    if(start < 0) start = 0;
    if(end >= size) end = size - 1;

    // check if the range is valid after adjustment
    if(start > end || start >= size){
        return result;
    }

    // optimization: pre-allocate memory for the vector
    result.reserve(static_cast<std::size_t>(end - start + 1));
    this -> update_last_accessed_time(elem -> second);

    for(long long i = start; i <= end; i++){
        result.push_back(deq[i]);
    }

    return result;
}

// Sets the list element at index to new_value
// Supports negative indexing
// Throws runtime_error if key does not exist
// Throws invalid_argument if key is not a list
// Throws out_of_range if index is out of bounds
void Database::lset(const std::string& key, long long index, const std::string& new_value){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);

    if(elem == this -> db.end()){
        throw std::runtime_error("no such key");
    }

    if(elem -> second.type != DataType::List){
        throw std::invalid_argument("Operation against a key holding the wrong kind of value");
    }

    auto& deq = std::get<std::deque<std::string>>(elem -> second.value);
    long long size = static_cast<long long>(deq.size());

    if(index < 0){
        index += size;
    }

    if(index < 0 || index >= size){
        throw std::out_of_range("index out of range");
    }

    this -> is_dirty++;
    this -> update_last_accessed_time(elem -> second);

    deq[index] = new_value;
}

// Removes all occurrences of elements equal to pattern from the list
// Returns the number of removed elements
// Throws runtime_error if key does not exist
// Throws invalid_argument if key is not a list
std::size_t Database::lrem(const std::string& key, const std::string& pattern){
    std::lock_guard<std::mutex> lock(this -> db_mutex);

    auto elem = get_valid_item(key);

    // if the key is not found - return 0, nothing was erased
    if(elem == this -> db.end()){
        return 0;
    }

    if(elem -> second.type != DataType::List){
        throw std::invalid_argument("There is no list at key");
    }

    std::size_t deleted = 0;
    auto& deq = std::get<std::deque<std::string>>(elem -> second.value);

    auto it = deq.begin();  // set iterator to the begin of deque

    while(it != deq.end()){
        if(*it == pattern){
            it = deq.erase(it);     // erase() returns next elem
            deleted++;
            this -> is_dirty++;
        }
        else{
            it++;
        }
    }

    this -> update_last_accessed_time(elem -> second);

    // if after deleting deque became emtpy - delete it from db
    if (deq.empty()) {
        this->db.erase(elem);
        this -> is_dirty++;
    }

    return deleted;
}