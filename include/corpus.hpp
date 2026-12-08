#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// corpus.hpp
//
// Thread-safe corpus manager.
//
// The corpus is the living memory of the fuzzer.  It starts with one entry
// (the original seed file) and grows every time a mutation finds new coverage.
// Worker threads pick a random entry from the corpus as the base for their
// next mutation instead of always starting from the original seed.
//
// This creates the feedback loop:
//   seed → mutation → new coverage → added to corpus →
//   mutated again from that point → deeper coverage → crash
//
// Thread safety: all public methods lock corpus_mtx before touching
// the in-memory corpus vector.  File I/O (save to disk) happens inside
// the lock to keep the corpus/ directory consistent with memory.
// ─────────────────────────────────────────────────────────────────────────────

#include <vector>
#include <string>
#include <mutex>
#include <random>
#include <fstream>
#include <cstdlib>
#include <sys/stat.h>

class Corpus {
public:
    // ── Construction ─────────────────────────────────────────────────────────
    // corpus_dir: path to the corpus/ subdirectory (created if absent).
    // seed: the initial seed bytes — always the first corpus entry.
    Corpus(const std::string& corpus_dir, const std::vector<uint8_t>& seed)
        : dir(corpus_dir), count(0)
    {
        mkdir(dir.c_str(), 0755);
        // Seed is entry 0 — never removed, always available.
        entries.push_back(seed);
        save_to_disk(seed, 0);
    }

    // ── pick() ───────────────────────────────────────────────────────────────
    // Return a random entry from the corpus.
    // Called by every worker thread at the top of its mutation loop.
    // With a small corpus (1 entry) this always returns the seed.
    // As the corpus grows, threads explore from increasingly advanced inputs.
    // The caller passes its own RNG (one per thread) — rand() is not thread-safe.
    std::vector<uint8_t> pick(std::mt19937& rng) {
        std::lock_guard<std::mutex> lk(mtx);
        if (entries.empty()) return {};
        size_t idx = std::uniform_int_distribution<size_t>(0, entries.size() - 1)(rng);
        return entries[idx];
    }

    // ── best() ───────────────────────────────────────────────────────────────
    // Return the largest entry in the corpus.
    // Used by the stall detector to pick the most "evolved" input to hand
    // to the math solver — larger files have typically passed more parsing
    // stages and are therefore closer to the deep code we want to reach.
    std::vector<uint8_t> best() {
        std::lock_guard<std::mutex> lk(mtx);
        if (entries.empty()) return {};
        const std::vector<uint8_t>* b = &entries[0];
        for (const auto& e : entries)
            if (e.size() > b->size()) b = &e;
        return *b;
    }

    // ── add() ────────────────────────────────────────────────────────────────
    // Add a new entry to the corpus and persist it to disk.
    // Called only when has_new_coverage() returned true for this input.
    void add(const std::vector<uint8_t>& input) {
        std::lock_guard<std::mutex> lk(mtx);
        entries.push_back(input);
        save_to_disk(input, static_cast<int>(entries.size()) - 1);
    }

    // ── size() ───────────────────────────────────────────────────────────────
    size_t size() {
        std::lock_guard<std::mutex> lk(mtx);
        return entries.size();
    }

private:
    std::string              dir;
    std::vector<std::vector<uint8_t>> entries;
    std::mutex               mtx;
    int                      count;

    void save_to_disk(const std::vector<uint8_t>& data, int idx) {
        std::string path = dir + "/corpus_" + std::to_string(idx) + ".bin";
        std::ofstream f(path, std::ios::binary);
        if (f.is_open())
            f.write(reinterpret_cast<const char*>(data.data()), data.size());
    }
};