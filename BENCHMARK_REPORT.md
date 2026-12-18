# Mini-Redis benchmark report

Release baseline: upstream commit `58bcc6590fef7233d7cae49a07d1a727604e4977`. The harness links the original implementation objects built by the repository Makefile. The production sources, headers and build configuration are unchanged.

## Implementation inspected

| Component | Implementation |
|---|---|
| CLI | Single-process command loop over stdin and stdout. Uses a three-entry cache. |
| Hash table | djb2 string hash, a vector of linked-list buckets, and separate chaining. Starts at 16 buckets and doubles after load exceeds 0.75. Rehash copies every entry into new buckets. There is no shrinking on deletion. |
| Prefix index | Each trie node stores a terminal flag and an `unordered_map<char, TrieNode*>`. Prefix lookup traverses the prefix and recursively materializes matching keys. Deletion prunes empty branches. |
| Range index | `std::map<std::string, bool>`, backed by a red-black tree in this libstdc++ build. `lower_bound` finds the start, then iteration emits keys through the inclusive upper bound. |
| Cache | `unordered_map` plus a doubly linked list with sentinel nodes. GET moves hits to the front and caches successful misses. SET fills or updates the cache and DEL invalidates entries. |
| Persistence | Timestamped plain-text SET and DEL records appended to `db.log`. Mutations flush the C++ stream. Construction replays the records into the hash table, trie, ordered map and cache. |

## Environment and reproduction

- AMD Ryzen 5 7535HS, 6 cores and 12 threads. Windows 11 Home build 26300 with approximately 15.3 GiB physical memory reported by Windows. Ubuntu 24.04.3 LTS on WSL2, kernel 6.6.87.2, with 7.4 GiB available to the guest as total RAM.
- GCC 13.3.0 with libstdc++, GNU Make 4.3 and Python 3.12.3. Release flags were `-std=c++17 -O3 -DNDEBUG -Wall -Wextra -Iinclude`. The benchmark is single-threaded with normal OS scheduling.
- Linux temporary build and working directories. On the measured host, `/tmp` was on the WSL ext4 virtual disk.

From the repository root inside Linux or WSL:

```sh
# Ubuntu prerequisites if missing
sudo apt-get update
sudo apt-get install -y g++ make python3
python3 benchmarks/run.py
python3 benchmarks/summarize.py benchmark_results.local.csv
```

The runner uses the Makefile to build the CLI in a temporary directory, links the benchmark driver to the same release objects, and runs every suite. Each recovery run uses a fresh temporary directory. The runner validates results before creating a new CSV and rejects existing output paths. Use `--output path.csv` for subsequent runs. Run `python3 benchmarks/summarize.py` without an argument to summarize the published CSV.

## Measurement methodology

- Seven reported trials per configuration follow one unreported warm-up. The C++ driver uses `std::mt19937` with seed 86123 and deterministic trial offsets. Workload generation, setup, result sorting for validation, and reference verification are outside the timed sections.
- Timings use `std::chrono::steady_clock`. A volatile accumulator consumes returned lengths or sizes. Hash and cache throughput use a separate batch pass to avoid per-operation clock calls. Latency includes clock overhead, the call wrapper, and consumption of the result. The raw CSV contains each trial's arithmetic mean, median and nearest-rank p95. Reported values summarize the seven trial statistics by median and show observed min–max variability.
- **Hash.** Unique 16-character hexadecimal keys and nonempty 31-character values. SET inserts all keys, GET and EXISTS use independently shuffled hits, and DEL removes all keys in shuffled order. All sizes use the production hash table. EXISTS times the same nonempty-value check as `Database::exists` on that table. The harness validates all seeded and deleted keys. The pre-sized control constructs the same class with enough buckets to avoid growth, and its upfront allocation is outside the timed insertion loop. A separate pass records inserts at exact load-factor crossings and checks the resulting load factor. It does not contribute to aggregate SET throughput.
- **Indexes.** The actual database methods return vectors of keys for 1,000 seeded queries in each size and selectivity band. Both methods read the same decimal-key corpus and materialize identical matching strings. Prefix results are compared as sets by sorting the trie output during verification. RANGE output is compared in order. The full scan traverses a contiguous sorted vector, with no early exit, and the reported index timings exclude setup, verification and sorting. Logging is disabled only for index setup by placing a directory named `db.log` in the isolated working directory, using the existing closed-stream code path.
- **Cache.** The same populated hash table serves the direct and LRU paths. The harness composes the original `LRUCache` and `HashTable` calls in the same order as `Database::retrieve` to enable a direct control on identical storage. Three entries match the CLI. Each timed pass follows 10,000 untimed lookups and measures 200,000 successful lookups. The skewed trace chooses one of three hot keys on 90% of draws and uses uniform sampling otherwise. A separate pass verifies every returned value and counts actual cache hits.
- **Recovery.** A child calls the production database API to insert N keys, update every fifth key and delete every tenth key. The child signals readiness after all operations return and then blocks with the database live. The Python parent sends SIGKILL and checks its exit status. A fresh process times database construction, including replay and index rebuild. The check covers every retained value, every deletion and full enumeration through both indexes and KEYS. Recovery rate uses all original key identities as the denominator, including expected deletions. The count of missing survivors, total key errors and file size are recorded separately.

## Limitations and source defects

- These are local single-threaded measurements. In-memory timings exclude CLI parsing, transport, output and persistence overhead. The synthetic key shapes and cache capacity affect generalization. The timer and harness overhead are especially visible on very short operations.
- Prefix and range results cover 0, 10, 100 and 1,000 matches. Index build cost, memory usage, and workloads returning most of the database were outside the measurement scope. Comparisons apply to the full-scan baselines used here.
- Recovery covers a process crash after completed writes, with the kernel and its page cache still running. It does not establish power-loss durability, recovery from a torn log tail, or recovery of in-flight operations. The production code uses stream flushes without `fsync` or equivalent, and replay is linear in log length.
- Source review found unsafe shallow assignment of owning pointers in `FLUSHALL`, leaving the trie and cache with dangling pointers. A zero-capacity LRU can attempt to evict a sentinel. The CLI uses capacity three and the benchmark avoids FLUSHALL. The empty-string value doubles as the missing-value sentinel in GET and EXISTS. The CLI also loops on EOF because it does not check the result of `getline`. These findings are separate from the measured paths.
- The log path silently skips writes when opening fails and does not surface later stream errors. The text format has no checksums or explicit record framing to detect an incomplete final value. The tested workload uses ordinary CLI-compatible tokens and a writable log.

## CSV fields

Each row is one measured trial for a configuration, or one resize event within a resize trial. Trial numbers run from 0 to 6. `batch_ns` is the duration of the throughput pass, the single resizing insert, or the recovery constructor, depending on the suite. Operation latency columns come from the separate per-call pass for hash and cache. Query rows store the match count per query, and resize rows use the same column for the one-based insertion ordinal. Recovery rows count the total replayed records under `operations` and the original key identities under `verified_keys`. Empty cells indicate an inapplicable field.

## Results

Cells with brackets show the median and observed range across seven trials.

### Hash table

| Keys | Operation | Variant | M ops/s | Mean ns | Median ns | p95 ns |
| --- | --- | --- | --- | --- | --- | --- |
| 10,000 | DEL | dynamic | 9.97 [7.82–10.12] | 126 [115–180] | 111 [110–150] | 170 [140–321] |
| 10,000 | EXISTS | dynamic | 10.90 [8.49–11.05] | 120 [110–160] | 110 [101–140] | 160 [141–261] |
| 10,000 | GET | dynamic | 10.81 [9.01–11.07] | 113 [111–159] | 110 [110–130] | 150 [141–260] |
| 10,000 | SET | dynamic | 2.71 [1.95–3.95] | 344 [288–458] | 140 [111–170] | 220 [161–290] |
| 10,000 | SET | presized | 9.49 [6.41–10.16] | 148 [122–178] | 120 [110–161] | 201 [150–240] |
| 100,000 | DEL | dynamic | 2.00 [1.78–2.13] | 533 [502–638] | 491 [480–561] | 792 [751–891] |
| 100,000 | EXISTS | dynamic | 2.10 [1.94–2.25] | 518 [481–558] | 481 [460–500] | 772 [731–801] |
| 100,000 | GET | dynamic | 2.13 [1.87–2.35] | 488 [476–528] | 461 [451–491] | 742 [731–782] |
| 100,000 | SET | dynamic | 0.79 [0.70–1.06] | 1,192 [996–1,283] | 374 [360–420] | 701 [671–801] |
| 100,000 | SET | presized | 2.79 [1.38–3.24] | 379 [372–480] | 350 [341–405] | 641 [611–778] |
| 1,000,000 | DEL | dynamic | 1.52 [1.48–1.56] | 694 [668–743] | 622 [611–642] | 963 [912–1,034] |
| 1,000,000 | EXISTS | dynamic | 1.56 [1.22–1.59] | 675 [663–723] | 600 [591–611] | 950 [921–992] |
| 1,000,000 | GET | dynamic | 1.53 [1.50–1.58] | 681 [660–704] | 601 [591–631] | 970 [921–1,042] |
| 1,000,000 | SET | dynamic | 0.67 [0.58–0.72] | 1,496 [1,408–1,794] | 500 [491–521] | 891 [862–951] |
| 1,000,000 | SET | presized | 1.92 [1.57–1.96] | 547 [529–571] | 451 [451–461] | 821 [792–842] |

### Dynamic rehashing

| Keys inserted | Growths | SET time dynamic / pre-sized | Largest resize at insert | Resize ms |
| --- | --- | --- | --- | --- |
| 10,000 | 10 | 3.50x | 6,145 | 1.323 [1.229–1.739] |
| 100,000 | 14 | 3.53x | 98,305 | 39.046 [37.671–54.759] |
| 1,000,000 | 17 | 2.88x | 786,433 | 581.830 [456.450–623.972] |

### Prefix and range queries

| Index | Keys | Matches per query | Scan ms per 1,000 | Index ms per 1,000 | Reduction | Speedup |
| --- | --- | --- | --- | --- | --- | --- |
| prefix | 10,000 | 0 | 32.62 [31.77–34.17] | 0.174 [0.117–0.525] | 99.47% | 187.71x |
| prefix | 10,000 | 10 | 32.89 [32.01–35.86] | 0.460 [0.420–1.165] | 98.60% | 71.52x |
| prefix | 10,000 | 100 | 33.52 [33.17–34.97] | 3.152 [2.663–5.837] | 90.59% | 10.63x |
| prefix | 10,000 | 1,000 | 45.95 [41.44–52.78] | 33.477 [27.187–39.963] | 27.14% | 1.37x |
| prefix | 100,000 | 0 | 359.73 [348.80–384.55] | 0.277 [0.235–1.390] | 99.92% | 1300.55x |
| prefix | 100,000 | 10 | 356.29 [338.54–372.43] | 1.343 [0.784–3.622] | 99.62% | 265.30x |
| prefix | 100,000 | 100 | 363.57 [350.81–382.18] | 16.693 [12.165–19.512] | 95.41% | 21.78x |
| prefix | 100,000 | 1,000 | 372.95 [364.88–389.10] | 125.908 [92.855–276.954] | 66.24% | 2.96x |
| range | 10,000 | 0 | 51.45 [48.95–52.76] | 0.206 [0.161–0.509] | 99.60% | 249.16x |
| range | 10,000 | 10 | 49.85 [47.37–55.00] | 0.903 [0.511–1.370] | 98.19% | 55.20x |
| range | 10,000 | 100 | 50.61 [48.57–53.60] | 3.688 [2.697–6.039] | 92.71% | 13.72x |
| range | 10,000 | 1,000 | 57.99 [57.44–61.47] | 24.826 [24.053–25.988] | 57.19% | 2.34x |
| range | 100,000 | 0 | 532.44 [524.37–546.44] | 0.756 [0.372–1.868] | 99.86% | 703.94x |
| range | 100,000 | 10 | 543.99 [520.53–561.61] | 1.100 [1.015–4.075] | 99.80% | 494.32x |
| range | 100,000 | 100 | 535.25 [522.46–555.02] | 14.479 [11.612–16.587] | 97.29% | 36.97x |
| range | 100,000 | 1,000 | 532.39 [510.73–581.81] | 117.732 [94.975–166.247] | 77.89% | 4.52x |

All 16,000 query comparisons passed, including empty results and ordered range output.

### Three-entry LRU

| Access pattern | Variant | Hit rate | M ops/s | Mean ns | Median ns | p95 ns |
| --- | --- | --- | --- | --- | --- | --- |
| uniform | direct | N/A | 2.16 [2.09–2.30] | 485 [474–516] | 460 [450–479] | 749 [730–780] |
| uniform | lru3 | 0.0050 [0.0015–0.0055]% | 1.63 [1.55–1.71] | 619 [603–644] | 580 [579–600] | 890 [879–920] |
| repeated | direct | N/A | 26.74 [23.31–29.49] | 53 [52–64] | 50 [50–60] | 60 [60–80] |
| repeated | lru3 | 100.0000 [100.0000–100.0000]% | 25.34 [23.81–26.52] | 58 [57–62] | 60 [60–60] | 70 [60–80] |
| skewed | direct | N/A | 11.78 [11.03–12.28] | 103 [101–108] | 50 [50–50] | 500 [470–520] |
| skewed | lru3 | 76.0600 [75.8980–76.4255]% | 7.28 [6.60–7.65] | 155 [153–164] | 70 [70–80] | 650 [640–700] |

### Process-crash recovery

| Inserted | Updates | Deletes | Survivors | Success | Lost keys | Replay ms | Log bytes |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 10,000 | 2,000 | 1,000 | 9,000 | 100.00% | 0 | 14.63 [14.00–16.17] | 674,668 [674,668–674,668] |
| 100,000 | 20,000 | 10,000 | 90,000 | 100.00% | 0 | 283.74 [271.87–404.29] | 6,866,668 [6,866,668–6,866,668] |

### What changed with workload

- Hash-only GET throughput fell from 10.81 million ops/s at 10,000 keys to 1.53 million at one million keys. Pre-sizing reduced the timed million-key insertion batch by a factor of 2.88, with bucket allocation moved to setup. The largest resize took 581.830 ms at the median, far beyond SET p95 because only 17 of the million inserts triggered growth.
- At 100,000 keys, the nonempty prefix workloads ranged from 2.96x to 265.30x faster than full scans. The nonempty range workloads ranged from 4.52x to 494.32x faster. The 100-match workload is a 0.1%-selectivity comparison with materialized results for both paths.
- The three-entry LRU reduced median throughput for all three tested patterns. It slowed skewed lookup throughput by about 38% despite a 76.06% hit rate. Repeated lookups achieved a 100% hit rate and still had about 5% lower median throughput than the direct path.
- Both recovery sizes passed every trial. The 100,000-key input produced 130,000 records and a 6,866,668-byte log. The restarted database contained 90,000 expected values and excluded all 10,000 deleted keys in each trial.
