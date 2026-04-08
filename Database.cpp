#include "Database.hpp"


// Sets a new value for the key and clears any existing expiration time (TTL)
void Database::set(const std::string& key, const std::string& value) {
    // Overwriting with a new DbValue ensures that has_expiration resets to false
    this->db[key] = {value, false, {}};
}


// Retrieves the value for a given key if it exists and hasn't expired.
// If the key has expired, it is erased from the database.
// Returns the value string, or an empty string if not found or expired.
std::string Database::get(const std::string& key){
    auto item = this -> db.find(key);

    // If the iterator hasn't reached the end of the map, it means it found a key
    if(item != this -> db.end()){

        // if there is no limit or limit is not reached - we can return value
        if(!item -> second.has_expiration || item -> second.expires_at > std::chrono::steady_clock::now()){
            return item -> second.value;
        }

        // if the limit is reached - erase key from db
        else{
            db.erase(item);
        }
    }
    return "";
}


// returns 1, if the key was deleted, otherwise - 0
bool Database::del(const std::string& key){
    // erase() returns the num of keys, which were erased
    bool is_erased = this -> db.erase(key);

    return is_erased;
}


// Returns true if the key exists and has not expired.
// Performs lazy expiration: if a key is found but expired, it is erased.
bool Database::exists(const std::string& key){
    auto item = this -> db.find(key);

    // check if the key is in db
    if(item != db.end()){

        // if key has no time limit or has not reached it - return true
        if(!item -> second.has_expiration || item -> second.expires_at > std::chrono::steady_clock::now()){
            return true;
        }

        // if key is expired - erase it
        else{
            db.erase(item);
        }
    }
    return false;
}


// if the key is not in db - adds it to db with value of 1
// if the value is int - increments it and returns incr value
// if value is not int - thorws runtime_error
long long Database::incr(const std::string& key){
    auto elem = this -> db.find(key);

    // if key is not found, add it to db with value of 1
    if(elem == this -> db.end()){
        set(key, "1");
        return 1;
    }

    // if the key is found and is convertable to long long
    // increase it and return
    try{
        // std::stoll() to convert string to long long
        long long elem_value = std::stoll(elem -> second);
        set(key, std::to_string(++elem_value));
        return elem_value;
    }

    // throw an error if we catch an error
    catch(std::out_of_range&){
        throw std::runtime_error("not an int");
    }
    catch(std::invalid_argument&){
        throw std::runtime_error("not an int");
    }
}


// returns a vector containing all keys present in the database
std::vector<std::string> Database::keys(void) const{
    std::vector<std::string> result;

    // reserve as much space as there is in db
    result.reserve(this -> db.size());

    for(const auto& elem : this -> db){
        result.push_back(elem.first);
    }

    return result;
}