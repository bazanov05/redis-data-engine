#pragma once
#include <unordered_map>
#include <string>
#include <stdexcept>
#include <vector>

class Database{
    private:
    std::unordered_map<std::string, std::string> db;

    public:
    void set(const std::string& key, const std::string& value);
    std::string get(const std::string& key) const;
    bool del(const std::string& key);
    bool exists(const std::string& key) const;
    long long incr(const std::string& key);
    std::vector<std::string> keys(void) const;
};