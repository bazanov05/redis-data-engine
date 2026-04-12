#pragma once
#include <unordered_map>
#include <string>
#include <stdexcept>
#include <vector>
#include <chrono>

// struct which describes value in our db
// taking into account TTL(time to live) keys
// not every key has expiration time - trace this with bool value
// describe time with chrono module
struct DbValue{
    std::string value;
    bool has_expiration = false;
    std::chrono::steady_clock::time_point expires_at;
};

class Database{
    private:
    std::unordered_map<std::string, DbValue> db;

    public:
    void set(const std::string& key, const std::string& value);
    std::string get(const std::string& key);
    bool del(const std::string& key);
    bool exists(const std::string& key);
    long long incr(const std::string& key);
    std::vector<std::string> keys(void);
    std::string ttl(const std::string& key);
    bool expire(const std::string& key, long long seconds);
};