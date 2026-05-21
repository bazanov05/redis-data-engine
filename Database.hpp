#pragma once
#include <unordered_map>
#include <string>
#include <stdexcept>
#include <vector>
#include <chrono>
#include <mutex>    // to protect shared data from synchronous access by multiple threads
#include <thread>   // to add background thread which will clean up expired keys
#include <algorithm>
#include <variant>
#include <deque>
#include <unordered_map>
#include <atomic>   // to prevent data races with is_dirty flag
#include <fstream>  // to save db to file
#include <optional> // for get the diff when the key does not exist and when the key is empty

// class, which contains allowed options for data type of value
enum class DataType{
    String,
    List,
    Hash
};


// struct which describes value in our db
// taking into account TTL(time to live) keys
// not every key has expiration time - trace this with bool value
// describe time with chrono module
// has label to tell which data type it contains
struct DbValue{
    std::variant<
        std::string,
        std::deque<std::string>,
        std::unordered_map<std::string, std::string>
    > value;            // our db can contain various data types
    DataType type;      // label that tells us which data type we contain
    bool has_expiration = false;
    std::chrono::steady_clock::time_point expires_at;
    std::chrono::steady_clock::time_point last_accessed;    // to track the time for LRU logic
};

class Database{
    private:
    std::unordered_map<std::string, DbValue> db;

    bool should_stop = false;   // condition on which clean up thread will stop his work
    std::thread background_thread;
    void background_cleanup(void);  // private function which will provide a cleanup of expired keys
    std::size_t current_bucket; // current bucket in hash map, where our cleanup thread was cleaning lately


    std::atomic<long long> is_dirty;     // a flag that specifies whether the database needs to be saved based on recent actions
    std::thread save_db_to_binary_file; // thread which wakes up every 60 sec and saves the db to binary file
    void background_save(void);     // private fuction which provides the saving to db
    void save_to_file(void);    // will be used in the fuction above and in the destructor as it is not relying on shoud_stop flag

    void read_from_file(void);  // private function which is called in constructor to recreate the db from binary file

    static const std::size_t MAX_KEYS = 1000;   // the limit of keys which our db can contain
    static const std::size_t KEYS_TO_CHECK = 5; // num of keys to draw and check
    void evict_if_needed(void);     // deletes keys if the limit is reached using LRU logic

    // acts as a lock for the 'db' map
    // it prevents race conditions by ensuring that the main server thread
    // and the background cleanup thread cannot modify the map at the same time
    std::mutex db_mutex;

    std::unordered_map<std::string, DbValue>::iterator get_valid_item(const std::string& key);
    void update_last_accessed_time(DbValue& key);
    std::size_t push_internal(const std::string& key, const std::string& value, bool is_left);
    std::string pop_internal(const std::string& key, bool is_left);

    public:
    void set(const std::string& key, const std::string& value);
    std::string get(const std::string& key);
    bool del(const std::string& key);
    bool exists(const std::string& key);
    long long incr(const std::string& key);
    std::vector<std::string> keys(void);
    std::string ttl(const std::string& key);
    bool expire(const std::string& key, long long seconds);
    Database(void);
    ~Database(void);
    std::size_t lpush(const std::string& key, const std::string& value);
    std::size_t rpush(const std::string& key, const std::string& value);
    std::size_t llen(const std::string& key);
    std::string lpop(const std::string& key);
    std::string rpop(const std::string& key);
    std::string lindex(const std::string& key, long long index);
    std::vector<std::string> lrange(const std::string& key, long long start, long long end);
    void lset(const std::string& key, long long index, const std::string& new_value);
    std::size_t lrem(const std::string& key, const std::string& pattern);
    std::size_t hset(const std::string& key, const std::string& field, const std::string value);
    std::string hget(const std::string& key, const std::string& field);
    bool hdel(const std::string& key, const std::string& field);
    std::vector<std::pair<std::string, std::string>> hgetall(const std::string& key);
    bool hexists(const std::string& key, const std::string& field);
    long long hlen(const std::string& key);
    long long hincrby(const std::string& key, const std::string& field, const long long increment);
    void save(void);
    std::size_t size(void);
    void flush(void);
    void mset(const std::vector<std::string>& keys, const std::size_t start_index = 1);
    std::vector<std::optional<std::string>> mget(const std::vector<std::string>& keys, const std::size_t start_index = 1);
    std::string type(const std::string& key);
};