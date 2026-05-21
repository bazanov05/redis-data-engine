#include "CommandProcessor.hpp"
#include <algorithm>
#include <cctype>

std::string CommandProcessor::execute(const std::vector<std::string>& command) {
    // Check if the command vector is empty to prevent crashes
    if (command.empty()) {
        return "-ERR empty command\r\n";
    }

    // The first element is always the command name
    std::string cmd = command[0];
    std::transform(cmd.begin(), cmd.end(), cmd.begin(), ::toupper); // chnage to upper to delete double ifs

    // Handle PING command for connectivity testing
    if (cmd == "PING") {
        return "+PONG\r\n";
    }

    if(cmd == "SET"){

        // SET command requires 3 arguments
        if(command.size() != 3){
            return "-ERR wrong number of arguments for 'set' command\r\n";
        }

        // if all is good, we set new value
        this -> db.set(command[1], command[2]);
        return "+OK\r\n";
    }

    if(cmd == "GET"){
        // GET command requires 2 arguments
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'get' command\r\n";
        }
        try{
            const auto value_from_db = this -> db.get(command[1]);
            if(value_from_db.empty()){
                // RESP format to handle the elements, which were not found in db
                return "$-1\r\n";
            }

            // RESP format: first length of value, then value
            return "$" + std::to_string(value_from_db.length()) + "\r\n" + value_from_db + "\r\n";
        }
        catch(std::invalid_argument& e){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "DEL"){
        // DEL requires at least one key
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'del' command\r\n";
        }

        const bool is_deleted = this -> db.del(command[1]);

        //Redis return nums of deleted keys in DEL operation
        if(is_deleted){
            return ":" + std::to_string(is_deleted) + "\r\n";
        }
        return ":0\r\n";
    }

    if(cmd == "EXISTS"){
        // EXISTS command requires two arguments
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'exists' command\r\n";
        }

        bool exists = this -> db.exists(command[1]);

        // if key exists, return 1, else 0
        if(exists){
            return ":1\r\n";
        }

        return ":0\r\n";
    }

    if(cmd == "INCR"){
        // INCR command requires two arguments
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'incr' command\r\n";
        }

        try{
            long long increased_value = this -> db.incr(command[1]);
            return ":" + std::to_string(increased_value) + "\r\n";
        }

        // catch the error when string is unconvertable to long long
        // or when string is too big for long long
        catch(const std::runtime_error&){
            return "-ERR value is not an integer or out of range of long long type\r\n";
        }

        // catch the error when the value is not a string
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "KEYS"){
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'keys' command\r\n";
        }

        if(command[1] != "*"){
            return "-ERR 'keys' command requires '*'\r\n";
        }

        std::vector<std::string> result = this -> db.keys();

        // response starts with the number of keys
        std::string response = "*" + std::to_string(result.size()) + "\r\n";

        for(const auto& key : result){

            // for each key we add his size and key
            response += "$" + std::to_string(key.length()) + "\r\n" + key + "\r\n";
        }

        return response;

    }

    if(cmd == "TTL"){
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'ttl' command\r\n";
        }

        std::string key = command[1];
        if (key.empty()) {
            return "-ERR 'ttl' command requires a non-empty key\r\n";
        }

        // return how many seconds are left
        // -2 means that key does not exist or has been expired
        // -1 means key has no expiraton time
        return ":" + this -> db.ttl(key) + "\r\n";
    }

    if(cmd == "EXPIRE"){
        // validate arguments: EXPIRE key seconds
        if(command.size() != 3){
            return "-ERR wrong number of arguments for 'expire' command\r\n";
        }
        std::string key = command[1];

        try{
            // convert string duration to long long
            long long seconds = std::stoll(command[2]);
            bool was_added_to_db = this -> db.expire(key, seconds); // update db and return status

            // return RESP format: 1 - success, 0 - failed
            return ":" + std::to_string(was_added_to_db) + "\r\n";
        }
        catch(std::invalid_argument){
            return "-ERR value is not an integer\r\n";
        }
        catch(std::out_of_range){
            return "-ERR number is too big for long long\r\n";
        }

    }

    if(cmd == "LPUSH"){
        // LPUSH command requires 3 args - lpush key value
        if(command.size() != 3){
            return "-ERR wrong number of arguments for 'lpush' command\r\n";
        }

        try{
            std::size_t deque_size = this -> db.lpush(command[1], command[2]);
            return ":" + std::to_string(deque_size) + "\r\n";
        }
        catch(std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "RPUSH"){
        // RPUSH command requires 3 args - rpush key value
        if(command.size() != 3){
            return "-ERR wrong number of arguments for 'rpush' command\r\n";
        }

        try{
            std::size_t deque_size = this -> db.rpush(command[1], command[2]);
            return ":" + std::to_string(deque_size) + "\r\n";
        }
        catch(std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "LLEN"){
        // LLEN command requires 2 args - llen key
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'llen' command\r\n";
        }

        try{
            std::size_t deque_size = this -> db.llen(command[1]);
            return ":" + std::to_string(deque_size) + "\r\n";
        }
        catch(std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "LPOP"){
        // lpop key
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'lpop' command\r\n";
        }

        try {
            std::string val = this->db.lpop(command[1]);

            // if pop_internal returned empty string, it means key doesn't exist
            if(val.empty()){
                return "$-1\r\n";
            }

            // return as Bulk String: $len\r\nvalue\r\n
            return "$" + std::to_string(val.length()) + "\r\n" + val + "\r\n";
        }
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "RPOP"){
        // rpop key
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'rpop' command\r\n";
        }

        try {
            std::string val = this->db.rpop(command[1]);

            if(val.empty()){
                return "$-1\r\n";
            }

            return "$" + std::to_string(val.length()) + "\r\n" + val + "\r\n";
        }
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "LINDEX"){
        // lindex key index
        if(command.size() !=3){
            return "-ERR wrong number of arguments for 'lindex' command\r\n";
        }

        try {
            // convert string to long long before passing by value to lindex
            long long idx = std::stoll(command[2]);
            std::string val = this->db.lindex(command[1], idx);

            if(val.empty()){
                return "$-1\r\n";
            }
            return "$" + std::to_string(val.length()) + "\r\n" + val + "\r\n";
        }
        catch (const std::invalid_argument& e) {
            std::string msg = e.what();
            // check, if it is the error from db or from long long convertation
            if (msg.find("wrong kind of value") != std::string::npos) {
                return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
            }
            // if the origin is not db - it is cause of long long convertation
            return "-ERR value is not an integer or out of range\r\n";
        }
        catch (const std::out_of_range&) {
            return "-ERR value is out of range\r\n";
        }
    }

    if(cmd == "LRANGE"){
        // lrange key start end
        if(command.size() != 4){
            return "-ERR wrong number of arguments for 'lrange' command\r\n";
        }

        try {
            long long start = std::stoll(command[2]);
            long long end = std::stoll(command[3]);

            std::vector<std::string> result = this->db.lrange(command[1], start, end);

            // RESP array starts with *
            std::string response = "*" + std::to_string(result.size()) + "\r\n";

            for(const auto& str : result){
                // each element in array is a Bulk String
                response += "$" + std::to_string(str.length()) + "\r\n" + str + "\r\n";
            }

            return response;
        }
        catch (const std::invalid_argument& e) {
            // we need to check if it's a stoll error or our DB's WRONGTYPE error
            std::string msg = e.what();

            // npos stays for no position, find() returns the position, where the string pattern starts
            // for us it means, that the error was caused not by wrong type in db, but in start or end vars
            if (msg.find("wrong kind of value") != std::string::npos) {
                return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
            }
            return "-ERR value is not an integer or out of range\r\n";
        }
        catch (const std::out_of_range&) {
            return "-ERR value is out of range\r\n";
        }
    }

    if(cmd == "LSET"){
        // lset key index new_value
        if(command.size() != 4){
            return "-ERR wrong number of arguments for 'lset' command\r\n";
        }

        try {
            long long idx = std::stoll(command[2]);
            this->db.lset(command[1], idx, command[3]);
            return "+OK\r\n";
        }
        catch (const std::out_of_range&) {
            return "-ERR index out of range\r\n";
        }
        catch (const std::runtime_error&) {
            return "-ERR no such key\r\n";
        }
        catch (const std::invalid_argument& e) {
            if (std::string(e.what()).find("wrong kind of value") != std::string::npos) {
                return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";    // error from db
            }
            return "-ERR value is not an integer\r\n"; // error from stoll()
        }
    }

    if(cmd == "LREM"){
        // lrem key pattern
        if(command.size() != 3){
            return "-ERR wrong number of arguments for 'lrem' command\r\n";
        }
        try{
            std::size_t deleted = this -> db.lrem(command[1], command[2]);
            return ":" + std::to_string(deleted) + "\r\n";
        }
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "HSET"){
        // hset key field value
        if(command.size() != 4){
            return "-ERR wrong number of arguments for 'hset' command\r\n";
        }

        try{
            std::size_t is_new = this -> db.hset(command[1], command[2], command[3]);
            return ":" + std::to_string(is_new) + "\r\n";
        }
        catch(std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "HGET"){
        // hget key field
        if(command.size() != 3){
            return "-ERR wrong number of arguments for 'hget' command\r\n";
        }

        try{
            std::string value = this->db.hget(command[1], command[2]);

            if(!value.empty()){
                // format bulk string: $len\r\nvalue\r\n
                return "$" + std::to_string(value.size()) + "\r\n" + value + "\r\n";
            }

            // format null bulk string
            return "$-1\r\n";
        }
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "HDEL"){
        // hdel key field
        if(command.size() != 3){
            return "-ERR wrong number of arguments for 'hdel' command\r\n";
        }

        try{
            int is_deleted = this->db.hdel(command[1], command[2]);
            return ":" + std::to_string(is_deleted) + "\r\n";
        }
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "HGETALL"){
        // hgetall key
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'hgetall' command\r\n";
        }

        try{
            std::vector<std::pair<std::string, std::string>> all_elements = this -> db.hgetall(command[1]);

            // mul 2 cause every pair contains two elements
            std::string result = "*" + std::to_string(all_elements.size() * 2) + "\r\n";
            for(const auto& it : all_elements){
                result += "$" + std::to_string(it.first.size()) + "\r\n" + it.first + "\r\n" +
                          "$" + std::to_string(it.second.size()) + "\r\n" + it.second+ "\r\n";
            }

            return  result;
        }
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "HEXISTS"){
        // hexists key field
        if(command.size() != 3){
            return "-ERR wrong number of arguments for 'hexists' command\r\n";
        }

        try{
            int exists = this -> db.hexists(command[1], command[2]);
            return ":" + std::to_string(exists) + "\r\n";
        }
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "HLEN"){
        // hlen key
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'hlen' command\r\n";
        }

        try{
            long long len = this -> db.hlen(command[1]);
            return ":" + std::to_string(len) + "\r\n";
        }
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
    }

    if(cmd == "HINCRBY"){
        // hincrby key field increment
        if(command.size() != 4){
            return "-ERR wrong number of arguments for 'hincrby' command\r\n";
        }

        long long inc;
        try {
            inc = std::stoll(command[3]);
        } catch (...) {
            return "-ERR value is not an integer or out of range\r\n";
        }

        try {
            long long result = this->db.hincrby(command[1], command[2], inc);
            return ":" + std::to_string(result) + "\r\n";
        }
        catch(const std::invalid_argument&){
            return "-WRONGTYPE Operation against a key holding the wrong kind of value\r\n";
        }
        catch(const std::runtime_error& e){
            return std::string("-") + e.what() + "\r\n";
        }
    }

    if(cmd == "SAVE"){
        // save
        if(command.size() != 1){
            return "-ERR wrong number of arguments for 'save' command\r\n";
        }
        try{
            this -> db.save();
            return "+OK\r\n";
        }
        catch(std::exception&){
            return "-ERR could not save the current db state\r\n";
        }
    }

    if(cmd == "DBSIZE"){
        // dbsize
        if(command.size() != 1){
            return "-ERR wrong number of arguments for 'dbsize' command\r\n";
        }
        try{
            std::size_t db_size = this -> db.size();
            return ":" + std::to_string(db_size) + "\r\n";
        }
        catch(std::exception&){
            return "-ERR there is no info about database size\r\n";
        }
    }

    if(cmd == "FLUSHDB"){
        // flushdb
        if(command.size() != 1){
            return "-ERR wrong number of arguments for 'flushdb' command\r\n";
        }
        try{
            this -> db.flush();
            return "+OK\r\n";
        }
        catch(std::exception&){
            return "-ERR could not flush the db\r\n";
        }
    }

    if(cmd == "MSET"){
        // mset key1 value1 ... key_n value_n
        if(command.size() % 2 != 1){
            return "-ERR wrong number of arguments for 'mset' command\r\n";
        }

        this -> db.mset(command, 1);

        return "+OK\r\n";
    }

    if(cmd == "MGET"){
        // mget key1 ... key_n
        if(command.size() < 2){
            return "-ERR wrong number of arguments for 'mget' command\r\n";
        }

        std::vector<std::optional<std::string>> res = this -> db.mget(command, 1);

        // array size
        std::string response = "*" + std::to_string(res.size()) + "\r\n";

        for (const auto& item : res) {
            if (!item.has_value()) {
                // if it is nullopt - send Null Bulk to RESP
                response += "$-1\r\n";
            } else {
                // if the value exists - send it, even it is empty
                response += "$" + std::to_string(item->length()) + "\r\n" + *item + "\r\n";
            }
        }

        return response;
    }

    if(cmd == "TYPE"){
        // type key
        if(command.size() != 2){
            return "-ERR wrong number of arguments for 'type' command\r\n";
        }

        std::string type = this -> db.type(command[1]);

        return "+" + type + "\r\n";
    }

    // Default response for unimplemented or unknown commands
    return "-ERR command not implemented yet\r\n";
}