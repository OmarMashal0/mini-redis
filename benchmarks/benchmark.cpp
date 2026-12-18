#include "database.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using Clock = std::chrono::steady_clock;
using Strings = std::vector<std::string>;
constexpr int trials = 7;
constexpr unsigned seed = 86123;
const std::string value = "value_0123456789_abcdefghijklmn";
volatile size_t observed = 0;

void check(bool condition) {
    if (!condition) throw std::runtime_error("benchmark verification failed");
}

double ns(Clock::time_point start) {
    return std::chrono::duration<double, std::nano>(Clock::now() - start).count();
}

struct Measurement {
    std::vector<double> samples;
    double batch_ns = 0;
    size_t count = 0;

    explicit Measurement(size_t operations, bool latency = true) : count(operations) {
        if (latency) samples.reserve(operations);
    }

    void record(double elapsed) { samples.push_back(elapsed); }

    void print(const std::string& suite, const std::string& workload,
               const std::string& variant, size_t keys, int rep,
               long long matches = -1, long long hits = -1,
               long long log_bytes = -1, long long verified = -1,
               long long errors = -1, long long survivors = -1,
               long long deleted = -1, long long lost = -1) {
        if (rep < 0) return;
        std::cout << suite << ',' << workload << ',' << variant << ',' << keys
                  << ',' << rep << ',' << count << ',' << batch_ns << ',';
        if (!samples.empty()) {
            std::sort(samples.begin(), samples.end());
            const size_t middle = samples.size() / 2;
            const double median = samples.size() % 2 ? samples[middle]
                : (samples[middle - 1] + samples[middle]) / 2;
            std::cout << std::accumulate(samples.begin(), samples.end(), 0.0) / samples.size()
                      << ',' << median << ',' << samples[(95 * samples.size() + 99) / 100 - 1];
        } else {
            std::cout << ",,";
        }
        for (long long field : {matches, hits, log_bytes, verified, errors, survivors, deleted, lost}) {
            std::cout << ',';
            if (field >= 0) std::cout << field;
        }
        std::cout << '\n';
    }
};

std::string indexedKey(size_t i) {
    std::string digits = std::to_string(i);
    return "user:" + std::string(8 - digits.size(), '0') + digits;
}

Strings indexedKeys(size_t count) {
    Strings keys;
    keys.reserve(count);
    for (size_t i = 0; i < count; ++i) keys.push_back(indexedKey(i));
    return keys;
}

// Odd multiplication is a permutation of unsigned 64-bit integers.
std::string hashKey(size_t i) {
    uint64_t bits = (i + 1) * UINT64_C(0x9e3779b97f4a7c15);
    std::string key(16, '0');
    for (char& digit : key) {
        digit = "0123456789abcdef"[bits & 15];
        bits >>= 4;
    }
    return key;
}

std::vector<size_t> order(size_t count, unsigned trial_seed) {
    std::vector<size_t> result(count);
    std::iota(result.begin(), result.end(), 0);
    std::mt19937 rng(trial_seed);
    std::shuffle(result.begin(), result.end(), rng);
    return result;
}

template<class Operation>
Measurement measure(size_t count, bool sample, Operation operation) {
    Measurement result(count, sample);
    const auto batch = Clock::now();
    for (size_t i = 0; i < count; ++i) {
        if (sample) {
            const auto start = Clock::now();
            observed += operation(i);
            result.record(ns(start));
        } else {
            observed += operation(i);
        }
    }
    result.batch_ns = ns(batch);
    return result;
}

// Separate batch and latency passes. Mutation passes start with fresh state.
template<class Prepare, class Operation>
Measurement twoPasses(size_t count, Prepare prepare, Operation operation, bool latency = true) {
    auto result = [&] {
        auto state = prepare();
        return measure(count, false, [&](size_t i) { return operation(state, i); });
    }();
    if (latency) {
        auto latency_state = prepare();
        auto samples = measure(count, true, [&](size_t i) { return operation(latency_state, i); });
        result.samples = std::move(samples.samples);
    }
    return result;
}

void hashBench() {
    for (size_t count : {10000, 100000, 1000000}) {
        Strings keys;
        keys.reserve(count);
        for (size_t i = 0; i < count; ++i) keys.push_back(hashKey(i));
        size_t buckets = 16;
        while (count > buckets * 3 / 4) buckets *= 2;
        for (int rep = -1; rep < trials; ++rep) {
            const auto permutation = order(count, seed + rep + 1);
            for (bool presized : {rep % 2 == 0, rep % 2 != 0}) {
                const size_t initial = presized ? buckets : 16;
                const std::string variant = presized ? "presized" : "dynamic";
                auto insert = [&](HashTable& table, size_t i) {
                    table.insert(keys[permutation[i]], value);
                    return size_t{1};
                };
                auto result = twoPasses(count, [&] { return HashTable(initial); }, insert);
                result.print("hash", "SET", variant, count, rep);

                if (!presized) {
                    HashTable traced;
                    size_t current_buckets = 16;
                    for (size_t i = 0; i < count; ++i) {
                        const auto start = Clock::now();
                        insert(traced, i);
                        const double elapsed = ns(start);
                        if (i + 1 == current_buckets * 3 / 4 + 1) {
                            current_buckets *= 2;
                            check(traced.loadFactor() == static_cast<double>(i + 1) / current_buckets);
                            Measurement event(1);
                            event.batch_ns = elapsed;
                            event.record(elapsed);
                            event.print("rehash", "threshold", "dynamic", count, rep, i + 1);
                        }
                    }
                }
            }
            auto filled = [&] {
                HashTable table;
                for (size_t i : permutation) table.insert(keys[i], value);
                return table;
            };
            auto table = filled();
            for (size_t i : permutation) check(table.retrieve(keys[i]) == value);
            auto reads = order(count, seed + 90 + rep + 1);
            for (bool exists : {false, true}) {
                auto lookup = [&](size_t i) {
                    const auto result = table.retrieve(keys[reads[i]]);
                    // Same predicate used by Database::exists.
                    return exists ? size_t(!result.empty()) : result.size();
                };
                auto result = measure(count, false, lookup);
                result.samples = measure(count, true, lookup).samples;
                result.print("hash", exists ? "EXISTS" : "GET", "dynamic", count, rep);
            }
            auto erase = [&](HashTable& target, size_t i) {
                target.remove(keys[reads[i]]);
                return size_t{1};
            };
            auto result = measure(count, false, [&](size_t i) { return erase(table, i); });
            for (size_t i : reads) check(table.retrieve(keys[i]).empty());
            auto latency_table = filled();
            result.samples = measure(count, true, [&](size_t i) { return erase(latency_table, i); }).samples;
            result.print("hash", "DEL", "dynamic", count, rep);
        }
    }
}

struct Query {
    std::string first;
    std::string last;
};

void indexBench() {
    // An existing directory at db.log makes the production stream remain closed.
    check(std::filesystem::create_directory("db.log"));
    for (size_t count : {10000, 100000}) {
        const auto keys = indexedKeys(count);  // already sorted for the range scan
        Database database(3);
        for (size_t i : order(count, seed)) database.insert(keys[i], value);
        for (const std::string suite : {"prefix", "range"}) {
            for (size_t width : {0, 10, 100, 1000}) {
                std::mt19937 rng(seed);
                std::vector<Query> queries;
                for (size_t i = 0; i < 1000; ++i) {
                    if (suite == "prefix") {
                        const size_t start = width ? (rng() % (count / width)) * width : rng() % count;
                        auto prefix = keys[start];
                        if (width == 0) prefix += 'x';
                        else if (width == 10) prefix.resize(prefix.size() - 1);
                        else if (width == 100) prefix.resize(prefix.size() - 2);
                        else prefix.resize(prefix.size() - 3);
                        queries.push_back({prefix, {}});
                    } else {
                        const size_t start = rng() % (count - width + 1);
                        if (width == 0) {
                            auto gap = keys[start % count] + 'x';
                            queries.push_back({gap, gap});
                        } else {
                            queries.push_back({keys[start], keys[start + width - 1]});
                        }
                    }
                }
                auto scan = [&](const Query& q) {
                    Strings result;
                    if (suite == "prefix") {
                        for (const auto& key : keys) {
                            if (key.compare(0, q.first.size(), q.first) == 0) result.push_back(key);
                        }
                    } else {
                        for (const auto& key : keys) {
                            if (key >= q.first && key <= q.last) result.push_back(key);
                        }
                    }
                    return result;
                };
                auto indexed = [&](const Query& q) {
                    return suite == "prefix" ? database.keysWithPrefix(q.first)
                                             : database.rangeQuery(q.first, q.last);
                };
                for (const auto& q : queries) {
                    const auto expected = scan(q);
                    auto actual = indexed(q);
                    if (suite == "prefix") std::sort(actual.begin(), actual.end());
                    check(actual == expected && actual.size() == width);
                }
                for (int rep = -1; rep < trials; ++rep) {
                    for (bool use_index : {rep % 2 == 0, rep % 2 != 0}) {
                        auto result = measure(queries.size(), false, [&](size_t i) {
                            const auto returned = use_index ? indexed(queries[i]) : scan(queries[i]);
                            return returned.size();
                        });
                        result.print(suite, std::to_string(width) + "_matches",
                                     use_index ? "indexed" : "scan", count, rep, width);
                    }
                }
            }
        }
    }
}

std::string cachedLookup(LRUCache& cache, const HashTable& table, const std::string& key,
                         size_t* hit_count = nullptr) {
    // The same calls and ordering as Database::retrieve. Hit counting is verification only.
    auto cached = cache.get(key);
    if (!cached.empty()) {
        if (hit_count) ++*hit_count;
        return cached;
    }
    auto result = table.retrieve(key);
    if (!result.empty()) cache.put(key, result);
    return result;
}

void cacheBench() {
    constexpr size_t count = 100000;
    constexpr size_t operations = 200000;
    Strings keys;
    HashTable table;
    for (size_t i = 0; i < count; ++i) {
        keys.push_back(hashKey(i));
        table.insert(keys.back(), value);
    }
    for (const std::string workload : {"uniform", "repeated", "skewed"}) {
        for (int rep = -1; rep < trials; ++rep) {
            std::mt19937 rng(seed + rep + 1);
            std::uniform_int_distribution<size_t> uniform(0, count - 1);
            std::uniform_int_distribution<size_t> hot(0, 2);
            std::bernoulli_distribution use_hot(0.90);
            std::vector<size_t> trace;
            for (size_t i = 0; i < operations + 10000; ++i) {
                if (workload == "repeated") trace.push_back(0);
                else if (workload == "skewed" && use_hot(rng)) trace.push_back(hot(rng));
                else trace.push_back(uniform(rng));
            }
            auto warm = [&](LRUCache& cache, bool cached) {
                for (size_t i = 0; i < 10000; ++i) {
                    const auto& key = keys[trace[i]];
                    observed += (cached ? cachedLookup(cache, table, key) : table.retrieve(key)).size();
                }
            };
            LRUCache verified_cache(3);
            warm(verified_cache, true);
            size_t hits = 0;
            for (size_t i = 10000; i < trace.size(); ++i) {
                const auto& key = keys[trace[i]];
                check(cachedLookup(verified_cache, table, key, &hits) == table.retrieve(key));
            }
            for (bool cached : {rep % 2 == 0, rep % 2 != 0}) {
                auto pass = [&](bool sample) {
                    LRUCache cache(3);
                    warm(cache, cached);
                    return measure(operations, sample, [&](size_t i) {
                        const auto& key = keys[trace[i + 10000]];
                        return (cached ? cachedLookup(cache, table, key) : table.retrieve(key)).size();
                    });
                };
                auto result = pass(false);
                result.samples = pass(true).samples;
                result.print("cache", workload, cached ? "lru3" : "direct", count, rep,
                             -1, cached ? static_cast<long long>(hits) : -1);
            }
        }
    }
}

void writeLog(size_t count, int rep) {
    const auto keys = indexedKeys(count);
    Database db(3);
    for (size_t i : order(count, seed + rep + 1)) db.insert(keys[i], "initial_" + std::to_string(i));
    for (size_t i = 0; i < count; i += 5) db.insert(keys[i], "updated_" + std::to_string(i));
    for (size_t i = 0; i < count; i += 10) db.remove(keys[i]);
    std::cout << "READY" << std::endl;
    // The runner kills this process while the Database instance is live.
    std::string input;
    if (!std::getline(std::cin, input)) throw std::runtime_error("runner closed stdin");
}

void recover(size_t count, int rep) {
    const auto start = Clock::now();
    Database db(3);
    const double elapsed = ns(start);
    const auto keys = indexedKeys(count);
    Strings expected_keys;
    size_t errors = 0;
    size_t lost = 0;
    for (size_t i = 0; i < count; ++i) {
        if (i % 10 == 0) {
            if (db.exists(keys[i]) || !db.retrieve(keys[i]).empty()) ++errors;
        } else {
            expected_keys.push_back(keys[i]);
            if (!db.exists(keys[i])) ++lost;
            const std::string expected = (i % 5 == 0 ? "updated_" : "initial_") + std::to_string(i);
            if (db.retrieve(keys[i]) != expected || !db.exists(keys[i])) ++errors;
        }
    }
    auto prefix_keys = db.keysWithPrefix("user:");
    std::sort(prefix_keys.begin(), prefix_keys.end());
    const bool indexes_ok = prefix_keys == expected_keys
        && db.rangeQuery(keys.front(), keys.back()) == expected_keys && db.keys() == expected_keys;
    Measurement result(count + count / 5 + count / 10, false);
    result.batch_ns = elapsed;
    result.print("recovery", "process_SIGKILL", "replay", count, rep, -1, -1,
                 std::filesystem::file_size("db.log"), count, errors,
                 expected_keys.size(), count / 10, lost);
    check(indexes_ok && errors == 0);
}

int main(int argc, char** argv) {
    std::cout << std::fixed << std::setprecision(2);
    if (argc == 2 && std::string(argv[1]) == "hash") hashBench();
    else if (argc == 2 && std::string(argv[1]) == "index") indexBench();
    else if (argc == 2 && std::string(argv[1]) == "cache") cacheBench();
    else if (argc == 4 && std::string(argv[1]) == "write") writeLog(std::stoull(argv[2]), std::stoi(argv[3]));
    else if (argc == 4 && std::string(argv[1]) == "recover") recover(std::stoull(argv[2]), std::stoi(argv[3]));
    else return 2;
}
