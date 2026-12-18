# 🗄️ Mini-Redis: High-Performance In-Memory Database

[![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)](https://en.cppreference.com/w/cpp/17)
[![Build](https://img.shields.io/badge/build-passing-brightgreen.svg)](#)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

📌 **Overview**  
Mini-Redis is a C++17 in-memory key-value database inspired by Redis.  
It supports core commands (SET, GET, DEL, EXISTS, KEYS, PREFIX, RANGE, FLUSHALL), automatic persistence, and efficient data structures like hash tables, tries, and LRU caches — all implemented from scratch.

---

## ✨ Features
- **SET / GET / DEL** → O(1) average time complexity  
- **EXISTS** → fast key existence check  
- **KEYS** → wildcard search (e.g., `KEYS user*`)  
- **PREFIX** → efficient prefix search via trie  
- **RANGE** → ordered range queries using red-black tree indexing  
- **FLUSHALL** → clear database in memory + persistence log  
- **Persistence** → append-only log with crash recovery  
- **LRU Cache** → hot key optimization  

---

## 📊 Time Complexity

| Command     | Average Case   | Worst Case   |
|-------------|----------------|--------------|
| **SET**     | O(1)           | O(n)         |
| **GET**     | O(1)           | O(n)         |
| **DEL**     | O(1)           | O(n)         |
| **EXISTS**  | O(1)           | O(n)         |
| **KEYS**    | O(k)           | O(n)         |
| **PREFIX**  | O(k)           | O(n)         |
| **RANGE**   | O(log n + k)   | O(n)         |
| **FLUSHALL**| O(n)           | O(n)         |

*(n = total keys, k = result size)*

---

## Performance Benchmarks

Single-threaded C++17 release build with GCC 13.3 and `-O3` on Ubuntu under WSL2. Results are medians of seven measured trials after one warm-up.

| Workload | Dataset and query shape | Linear scan | Mini-Redis |
| --- | --- | ---: | ---: |
| Hash-table GET | 1,000,000 keys, 1,000,000 shuffled successful lookups per trial | | 1.53M lookups/s |
| Prefix search | 100,000 keys, 1,000 queries with 100 matches each | 363.57 ms | 16.69 ms (21.78× speedup) |
| Range query | 100,000 keys, 1,000 queries with 100 matches each | 535.25 ms | 14.48 ms (36.97× speedup) |
| Append-only log replay | 100,000 initial keys, 20,000 updates, 10,000 deletes | | 283.74 ms, all 90,000 surviving values and 10,000 deletions verified in each trial |

GET measures the in-memory hash table directly. End-to-end CLI, cache, and persistence costs are outside that measurement. The index timings include materializing the matching keys. Recovery measures replay and index rebuild after `SIGKILL` following completed writes. Power-loss durability was outside the test.

[Detailed report and reproduction instructions](BENCHMARK_REPORT.md) · [Raw measurements](benchmark_results.csv) · [Benchmark scripts](benchmarks/)

## 🛠️ Installation

### Prerequisites
- **C++17 compiler** (GCC 7+, Clang 5+, or MSVC 2017+)  
- **Make** (GNU Make or MinGW/MSYS2 on Windows)  
- OS: Linux, macOS, or Windows  

### Build & Run

#### Linux / macOS
```bash
git clone https://github.com/OmarMashal0/mini-redis.git
cd mini-redis
make
./mini_redis
```

#### Windows (MinGW / MSYS2)
```bash
git clone https://github.com/OmarMashal0/mini-redis.git
cd mini-redis
mingw32-make
mini_redis.exe
```

#### Windows (MSVC / Visual Studio 2017+)
1. Open Visual Studio and create a new C++ project.  
2. Add all `.cpp` and `.h` files from `mini-redis/`.  
3. Set language standard to **C++17**.  
4. Build → Run → Output: `mini_redis.exe`.  

---

## 📋 Commands

| Command           | Description                 | Example               |
|-------------------|-----------------------------|-----------------------|
| `SET key value`   | Store a key-value pair      | `SET user1 john`      |
| `GET key`         | Retrieve value by key       | `GET user1`           |
| `DEL key`         | Delete a key                | `DEL user1`           |
| `EXISTS key`      | Check if key exists         | `EXISTS user1`        |
| `KEYS pattern`    | Find keys by wildcard       | `KEYS user*`          |
| `PREFIX prefix`   | Find keys by prefix         | `PREFIX user`         |
| `RANGE start end` | Keys in sorted range        | `RANGE a z`           |
| `FLUSHALL`        | Clear all keys              | `FLUSHALL`            |
| `HELP`            | Show available commands     | `HELP`                |
| `EXIT`            | Quit program                | `EXIT`                |

---

## 💡 Example Usage
```
> set user1 omar
OK
> set user2 mashal
OK
> get user1
omar
> keys user*
user1 user2
> prefix user
user1 user2
> range a z
user1 user2
> del user1
OK
> exists user1
0
> flushall
OK
> keys *
(empty)
```

---

## 🏗️ Project Structure
```
mini-redis/
├── include/           # header files
│   ├── database.h     # database interface
│   ├── hash_table.h   # hash table
│   ├── lru_cache.h    # lru cache
│   └── trie.h         # trie data structure
├── src/               # implementation files
│   ├── database.cpp   # database logic and persistence
│   ├── hash_table.cpp # hash table
│   ├── lru_cache.cpp  # lru cache
│   └── trie.cpp       # trie
├── main.cpp           # cli interface
├── Makefile           # build config
├── README.md          # this file
└── LICENSE            # license
```

---

## 📝 License
This project is licensed under the MIT License – see [LICENSE](LICENSE)
