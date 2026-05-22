# Redis-like In-Memory Database — Data Engine

> ⚠️ **Note on repository completeness:** This repository contains only the **data engine branch**, pushed directly from GitLab. The files responsible for the **TCP server** and **RESP protocol parser** were developed by a teammate and are **not included here**. The project is not buildable as a standalone executable from this branch alone — see the [Project Structure](#project-structure) section for details.

---

## Table of Contents

- [Overview](#overview)
- [Project Structure](#project-structure)
- [My Contribution — The Data Engine](#my-contribution--the-data-engine)
- [Architecture](#architecture)
- [Supported Commands](#supported-commands)
  - [String Commands](#string-commands)
  - [List Commands](#list-commands)
  - [Hash Commands](#hash-commands)
  - [Key Management Commands](#key-management-commands)
  - [Database Management Commands](#database-management-commands)
- [Internal Design Decisions](#internal-design-decisions)
  - [Data Storage Model](#data-storage-model)
  - [TTL and Key Expiration](#ttl-and-key-expiration)
  - [LRU Eviction Policy](#lru-eviction-policy)
  - [Persistence — RDB Snapshots](#persistence--rdb-snapshots)
  - [Thread Safety and Concurrency](#thread-safety-and-concurrency)
- [RESP Protocol Response Format](#resp-protocol-response-format)
- [File Reference](#file-reference)
- [Missing Files (Teammate's Work)](#missing-files-teammates-work)
- [Building and Running](#building-and-running)

---

## Overview

This project is a Redis-inspired, in-memory key-value database written in **C++17**. It supports three data types (strings, lists, and hashmaps), key expiration via TTL, LRU-based memory eviction, binary persistence to disk, and multi-threaded background operations.

The codebase was split into two branches developed in parallel on GitLab:

- **Data engine** (this branch) — the in-memory storage layer, command processing, persistence, and eviction logic. **This is my work.**
- **Server + parser** (teammate's branch, not included) — the TCP server that accepts client connections and the RESP protocol parser that tokenizes raw input into command vectors.

---

## Project Structure

```
.
├── Database.hpp              # Main database class declaration + data structures
├── Database_core.cpp         # Core DB operations: expiration, persistence, eviction, background threads
├── Database_string.cpp       # String type commands: SET, GET, INCR, MSET, MGET
├── Database_list.cpp         # List type commands: LPUSH, RPUSH, LPOP, RPOP, LRANGE, etc.
├── Database_hashmap.cpp      # Hash type commands: HSET, HGET, HDEL, HGETALL, HINCRBY, etc.
├── CommandProcessor.hpp      # CommandProcessor class declaration
├── CommandProcessor.cpp      # Dispatches parsed commands to Database methods, formats RESP responses
│
│   ── MISSING (teammate's files) ──
├── Server.hpp / Server.cpp         ← TCP server, socket management, client connections
└── Parser.hpp / Parser.cpp         ← RESP protocol parser: raw bytes → vector<string> commands
```

The `CommandProcessor` sits at the boundary between the two branches — it receives a `vector<string>` (produced by the parser) and calls the appropriate `Database` method, returning a RESP-formatted string (consumed by the server to send back to the client).

---

## My Contribution — The Data Engine

I was solely responsible for the following components:

- **`Database` class** — the entire in-memory storage engine, covering all three data types, TTL management, background expiration, LRU eviction, and binary file persistence.
- **`CommandProcessor` class** — the command dispatcher that maps command names to `Database` method calls and serializes results into valid RESP responses.

Everything described in this README from this point forward refers to code written by me.

---

## Architecture

```
Client TCP connection
        │
        ▼
  [ Parser ]           ← teammate's code (not in this repo)
  raw bytes → vector<string>
        │
        ▼
  [ CommandProcessor ]  ← my code
  dispatches command, formats RESP response
        │
        ▼
  [ Database ]          ← my code
  ┌─────────────────────────────────┐
  │  unordered_map<string, DbValue> │
  │  ┌──────────┬──────────────┐    │
  │  │  String  │ std::string  │    │
  │  │  List    │ std::deque   │    │
  │  │  Hash    │ unordered_map│    │
  │  └──────────┴──────────────┘    │
  │                                 │
  │  Background thread 1:           │
  │    Expired key cleanup (100ms)  │
  │  Background thread 2:           │
  │    Disk persistence (60s)       │
  └─────────────────────────────────┘
        │
        ▼
  [ database.rdb ]  — binary snapshot file
```

---

## Supported Commands

All commands follow standard Redis semantics. `CommandProcessor` validates argument counts and catches exceptions from the `Database` layer, converting them to RESP error strings.

### String Commands

| Command | Syntax | Description |
|---|---|---|
| `SET` | `SET key value` | Sets a string value. Clears any existing TTL on the key. |
| `GET` | `GET key` | Returns the string value. Returns null bulk string if not found. |
| `INCR` | `INCR key` | Increments the integer value by 1. Creates the key with value `1` if it doesn't exist. Returns an error if the value is not a valid integer. |
| `MSET` | `MSET key1 val1 key2 val2 ...` | Sets multiple key-value pairs atomically. Clears TTL on all affected keys. |
| `MGET` | `MGET key1 key2 ...` | Returns values for multiple keys. Non-existent or wrong-type keys return null bulk strings. |

### List Commands

Lists are implemented as `std::deque<std::string>`, allowing O(1) operations at both ends.

| Command | Syntax | Description |
|---|---|---|
| `LPUSH` | `LPUSH key value` | Pushes a value to the front of the list. Creates the list if the key doesn't exist. Returns the new list length. |
| `RPUSH` | `RPUSH key value` | Pushes a value to the back of the list. Creates the list if the key doesn't exist. Returns the new list length. |
| `LPOP` | `LPOP key` | Removes and returns the first element. Deletes the key if the list becomes empty. |
| `RPOP` | `RPOP key` | Removes and returns the last element. Deletes the key if the list becomes empty. |
| `LLEN` | `LLEN key` | Returns the length of the list, or 0 if the key doesn't exist. |
| `LINDEX` | `LINDEX key index` | Returns the element at the given index. Supports negative indexing (`-1` = last element). |
| `LRANGE` | `LRANGE key start end` | Returns a slice of the list. Both ends are inclusive. Supports negative indices and clamps out-of-range values. |
| `LSET` | `LSET key index value` | Overwrites the element at the given index. Raises an error if the key doesn't exist or the index is out of range. |
| `LREM` | `LREM key pattern` | Removes all elements equal to `pattern` from the list. Returns the count of removed elements. Deletes the key if the list becomes empty. |

### Hash Commands

Hashes are implemented as `std::unordered_map<std::string, std::string>`.

| Command | Syntax | Description |
|---|---|---|
| `HSET` | `HSET key field value` | Sets a field in a hash. Returns `1` if the field is new, `0` if it was updated. |
| `HGET` | `HGET key field` | Returns the value of a field, or null bulk string if not found. |
| `HDEL` | `HDEL key field` | Removes a field from the hash. Returns `1` if deleted, `0` if not found. Deletes the key if the hash becomes empty. |
| `HGETALL` | `HGETALL key` | Returns all field-value pairs as a flat RESP array (field, value, field, value, ...). |
| `HEXISTS` | `HEXISTS key field` | Returns `1` if the field exists in the hash, `0` otherwise. |
| `HLEN` | `HLEN key` | Returns the number of fields in the hash, or `0` if the key doesn't exist. |
| `HINCRBY` | `HINCRBY key field increment` | Increments the integer value of a hash field by the given amount. Creates the key/field if they don't exist. |

### Key Management Commands

| Command | Syntax | Description |
|---|---|---|
| `DEL` | `DEL key` | Deletes a key regardless of its type. Returns `1` if deleted, `0` if not found. |
| `EXISTS` | `EXISTS key` | Returns `1` if the key exists and has not expired, `0` otherwise. |
| `EXPIRE` | `EXPIRE key seconds` | Sets a TTL on a key in seconds. Returns `1` on success, `0` if the key doesn't exist. |
| `TTL` | `TTL key` | Returns remaining TTL in seconds. Returns `-1` if the key has no expiration, `-2` if the key doesn't exist or has expired. |
| `KEYS` | `KEYS *` | Returns all currently valid (non-expired) keys as a RESP array. |
| `TYPE` | `TYPE key` | Returns the type of the value stored at key: `string`, `list`, `hash`, or `none`. |
| `PING` | `PING` | Returns `+PONG`. Used for connectivity checks. |

### Database Management Commands

| Command | Syntax | Description |
|---|---|---|
| `SAVE` | `SAVE` | Triggers an immediate synchronous snapshot to `database.rdb`. |
| `DBSIZE` | `DBSIZE` | Returns the total number of keys currently in the database. |
| `FLUSHDB` | `FLUSHDB` | Removes all keys from the database. |

---

## Internal Design Decisions

### Data Storage Model

All values are stored in an `std::unordered_map<std::string, DbValue>`. The `DbValue` struct uses `std::variant` to hold one of three possible data types:

```cpp
struct DbValue {
    std::variant<
        std::string,
        std::deque<std::string>,
        std::unordered_map<std::string, std::string>
    > value;
    DataType type;          // enum: String, List, Hash
    bool has_expiration;
    std::chrono::steady_clock::time_point expires_at;
    std::chrono::steady_clock::time_point last_accessed;  // for LRU
};
```

Using `std::variant` avoids heap allocation for each value type and keeps the struct self-contained. The `type` field acts as a discriminator tag to avoid relying on `std::visit` everywhere — it enables fast type-mismatch checks before any variant access.

### TTL and Key Expiration

Key expiration uses a **lazy deletion + background sweep** dual strategy:

**Lazy deletion** — `get_valid_item()` is called by every read and write method. It checks whether a key has expired at the moment of access and deletes it immediately if so, before returning an "not found" result. This means stale keys are cleaned up on the access path without any extra overhead.

**Background sweep** — a dedicated thread (`background_cleanup`) wakes up every 100ms and scans up to 20 keys per wake-up. It tracks `current_bucket` so it progresses through the hash map's internal bucket structure incrementally across wake-ups, rather than restarting from the beginning each time. If more than 25% of the sampled keys are found to be expired in a single pass, the sweep repeats immediately to drain the expiration backlog faster.

### LRU Eviction Policy

The database enforces a hard cap of **1,000 keys** (`MAX_KEYS`). When a new key is about to be inserted and the cap is reached, `evict_if_needed()` runs an approximate LRU eviction:

1. It samples **5 keys** (`KEYS_TO_CHECK`) from the hash map starting at `current_bucket`.
2. It finds the key with the oldest `last_accessed` timestamp among those 5.
3. It evicts that key.

This is intentionally approximate (similar to Redis's own LRU implementation) — a true LRU would require a sorted structure which would add overhead on every read. The sampled approach is O(1) in practice and sufficient for memory bounding.

Every read and write operation calls `update_last_accessed_time()` on the accessed `DbValue` to keep timestamps current.

### Persistence — RDB Snapshots

The database persists state to a binary file `database.rdb` in a custom format. Each record is serialized as:

```
[key_len: size_t][key: char*][data_type: int][has_expiration: bool]
  [time_left_seconds: long long (only if has_expiration)]
  [value: type-specific binary layout]
```

Value serialization varies by type. Strings write a length-prefixed byte sequence. Lists write the element count followed by length-prefixed strings for each element. Hashmaps write the field count followed by length-prefixed field and value strings for each pair.

**Automatic saves** run every 60 seconds in a background thread (`background_save`). The save is skipped if the `is_dirty` atomic counter is zero, meaning no changes have occurred since the last write. The counter increments on every mutation and resets to zero after each save.

**Manual saves** are available via the `SAVE` command, which bypasses the dirty check and writes immediately.

On startup, the constructor calls `read_from_file()` to reconstruct the database from `database.rdb` before any client connections are accepted. TTLs are restored by reading the remaining seconds from the file and recalculating `expires_at` relative to the current `steady_clock::now()`.

On shutdown, the destructor signals background threads to stop, joins them, then performs a final `save_to_file()` call to ensure no data is lost.

### Thread Safety and Concurrency

All public `Database` methods acquire `db_mutex` via `std::lock_guard` at the start of execution. The internal helper methods `push_internal()` and `pop_internal()` are called from their respective public wrappers which already hold the lock, so they intentionally do not re-acquire it.

The `is_dirty` flag is declared as `std::atomic<long long>` to allow the background save thread to read it without holding the main mutex.

The `should_stop` boolean is used to signal background threads to exit their loops gracefully. The destructor calls `join()` on both threads before the object is destroyed, ensuring no dangling thread references.

---

## RESP Protocol Response Format

`CommandProcessor` formats all responses using the **Redis Serialization Protocol (RESP)**:

| Type | Format | Example |
|---|---|---|
| Simple string | `+value\r\n` | `+OK\r\n` |
| Error | `-ERR message\r\n` | `-ERR wrong number of arguments\r\n` |
| Integer | `:number\r\n` | `:42\r\n` |
| Bulk string | `$len\r\nvalue\r\n` | `$5\r\nhello\r\n` |
| Null bulk string | `$-1\r\n` | (key not found) |
| Array | `*count\r\n` + elements | Used for `KEYS`, `LRANGE`, `HGETALL`, `MGET` |

---

## File Reference

| File | Responsibility |
|---|---|
| `Database.hpp` | Class declaration, `DbValue` struct, `DataType` enum, all method signatures |
| `Database_core.cpp` | Constructor/destructor, background threads, expiration sweep, persistence (save/load), eviction, `DEL`, `EXISTS`, `KEYS`, `TTL`, `EXPIRE`, `TYPE`, `DBSIZE`, `FLUSHDB`, `SAVE` |
| `Database_string.cpp` | `SET`, `GET`, `INCR`, `MSET`, `MGET` |
| `Database_list.cpp` | `LPUSH`, `RPUSH`, `LPOP`, `RPOP`, `LLEN`, `LINDEX`, `LRANGE`, `LSET`, `LREM` |
| `Database_hashmap.cpp` | `HSET`, `HGET`, `HDEL`, `HGETALL`, `HEXISTS`, `HLEN`, `HINCRBY` |
| `CommandProcessor.hpp` | `CommandProcessor` class declaration |
| `CommandProcessor.cpp` | Command dispatch, argument validation, RESP formatting for all supported commands |

---

## Missing Files (Teammate's Work)

This branch only contains the **data engine** component. The following files, developed by my teammate, are **not present in this repository** and are required for a fully functional server:

| Missing File | Purpose |
|---|---|
| `Server.hpp` / `Server.cpp` | TCP server implementation — creates a listening socket, accepts client connections, manages I/O per connection, and routes raw incoming data to the parser |
| `Parser.hpp` / `Parser.cpp` | RESP protocol parser — reads raw byte streams from clients and tokenizes them into `std::vector<std::string>` command vectors that `CommandProcessor::execute()` expects |

Without these files, the project cannot be compiled into a runnable server. The full integrated project lives on the original GitLab repository. This GitHub repository was created specifically to showcase the data engine portion of the work.

---

## Building and Running

> The project **cannot be built from this branch alone** due to the missing server and parser files described above.

If you have the complete source (all files from both branches), a basic build with g++ would look like:

```bash
g++ -std=c++17 -pthread \
    Database_core.cpp \
    Database_string.cpp \
    Database_list.cpp \
    Database_hashmap.cpp \
    CommandProcessor.cpp \
    Server.cpp \
    Parser.cpp \
    main.cpp \
    -o redis_server
```

The server persists data to `database.rdb` in the working directory. On restart, it automatically reloads that file.