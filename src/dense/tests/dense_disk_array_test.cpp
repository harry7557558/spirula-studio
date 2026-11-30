// DiskArray against a std::vector over random appends, reads, updates, truncations and sorts,
// at budgets from one record to never spilling, then readers on several threads.
#include "dense/DiskArray.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <random>
#include <thread>

namespace fs = std::filesystem;
using namespace spirula::dense;

namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
struct Wide { uint64_t key; double payload[11]; };
struct Fixture {
    fs::path root = fs::temp_directory_path() /
        ("spirula-disk-array-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Fixture() { fs::create_directories(root); }
    ~Fixture() { std::error_code error; fs::remove_all(root,error); }
};

template<class T, class Make, class Key> void model_check(const fs::path& file, uint64_t budget, uint32_t seed, Make make, Key key) {
    std::mt19937_64 random(seed);
    DiskArray<T> array(file,budget);
    std::vector<T> model;
    auto same = [&](uint64_t i) { return key(array[i]) == key(model[(size_t)i]); };
    for (int step = 0; step < 6000; ++step) {
        const auto choice = random() % 100;
        if (choice < 55 || model.empty()) { const T value = make(random()); array.push_back(value); model.push_back(value); }
        else if (choice < 80) { const auto i = random() % model.size(); require(same(i),"random read disagreed with the model"); }
        else if (choice < 92) { const auto i = random() % model.size(); const T value = make(random()); array.set(i,value); model[(size_t)i] = value; }
        else if (choice < 96) { const auto n = 1 + random() % model.size(); array.resize(n); model.resize((size_t)n); }
        else if (choice < 98) {
            auto less = [&](const T& a,const T& b) { return key(a) < key(b); };
            array.sort(less,std::max<uint64_t>(budget,64 * sizeof(T))); std::stable_sort(model.begin(),model.end(),less);
        } else if (choice == 98) { array.clear(); model.clear(); }
        else {
            // Binary search: far-apart probes that end inside one block.
            const auto i = random() % model.size(); require(same(i) && same(0) && same(model.size() - 1),"probe disagreed with the model");
        }
        require(array.size() == model.size(),"size disagreed with the model");
    }
    uint64_t i = 0;
    for (const auto value : array) { require(key(value) == key(model[(size_t)i]),"scan disagreed with the model"); ++i; }
    require(i == model.size(),"scan length disagreed with the model");
}
}

int main() {
    try {
        Fixture fixture;
        const auto file = fixture.root / "array.bin";
        uint32_t seed = 1;
        for (uint64_t records : {1ull,2ull,3ull,7ull,64ull,1000ull,1ull << 20}) {
            model_check<uint32_t>(file,records * sizeof(uint32_t),seed++,[](uint64_t r) { return (uint32_t)r; },[](uint32_t v) { return v; });
            model_check<Wide>(file,records * sizeof(Wide),seed++,[](uint64_t r) { Wide w{}; w.key = r % 97; w.payload[10] = (double)r; return w; },
                              [](const Wide& w) { return std::make_pair(w.key,w.payload[10]); });
        }
        require(!fs::exists(file),"an array left its spill file behind");
        {
            DiskArray<Wide> array(file,64 * sizeof(Wide));
            const uint64_t count = 200000;
            for (uint64_t i = 0; i < count; ++i) { Wide w{}; w.key = i; w.payload[0] = (double)i * 0.5; array.push_back(w); }
            require(array.spilled() && fs::file_size(file) <= count * sizeof(Wide),"large array did not spill");
            std::atomic<bool> failed{false};
            auto reader = [&](uint32_t thread_seed) {
                std::mt19937_64 random(thread_seed);
                for (int n = 0; n < 20000 && !failed; ++n) {
                    const auto i = n % 3 ? random() % count : (uint64_t)n * 7 % count;
                    const auto w = array[i];
                    if (w.key != i || w.payload[0] != (double)i * 0.5) failed = true;
                }
            };
            std::vector<std::thread> threads;
            for (uint32_t t = 0; t < 8; ++t) threads.emplace_back(reader,t + 100);
            for (auto& thread : threads) thread.join();
            require(!failed,"concurrent readers saw a record that was not the one stored");
            uint64_t next = 0;
            for (const auto w : array) { require(w.key == next,"scan after concurrent reads changed order"); ++next; }
        }
        std::printf("PASS spill array against an in-memory model, block reuse and concurrent readers\n");
        return 0;
    } catch (const std::exception& error) { std::fprintf(stderr,"FAIL: %s\n",error.what()); return 1; }
}
