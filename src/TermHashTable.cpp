#include "docsearch/TermHashTable.hpp"
#include <functional>

namespace docsearch {

TermHashTable::TermHashTable(std::size_t buckets) : buckets_(buckets) {}

std::size_t TermHashTable::bucketIndex(std::string_view term) const {
    return std::hash<std::string_view>{}(term) % buckets_.size();
}

std::vector<Posting>* TermHashTable::find(std::string_view term) {
    for (auto& e : buckets_[bucketIndex(term)])
        if (e.first == term) return &e.second;
    return nullptr;
}

const std::vector<Posting>* TermHashTable::find(std::string_view term) const {
    for (const auto& e : buckets_[bucketIndex(term)])
        if (e.first == term) return &e.second;
    return nullptr;
}

std::vector<Posting>& TermHashTable::getOrCreate(const std::string& term) {
    if (auto* p = find(term)) return *p;
    if (count_ + 1 > buckets_.size()) rehash(buckets_.size() * 2);  // load factor 1
    auto& bucket = buckets_[bucketIndex(term)];
    bucket.emplace_back(term, std::vector<Posting>{});
    ++count_;
    return bucket.back().second;
}

bool TermHashTable::erase(std::string_view term) {
    auto& bucket = buckets_[bucketIndex(term)];
    for (auto it = bucket.begin(); it != bucket.end(); ++it) {
        if (it->first == term) {
            bucket.erase(it);
            --count_;
            return true;
        }
    }
    return false;
}

void TermHashTable::rehash(std::size_t newBuckets) {
    std::vector<std::list<Entry>> old(newBuckets);
    old.swap(buckets_);
    for (auto& bucket : old)
        for (auto& e : bucket)
            buckets_[bucketIndex(e.first)].push_back(std::move(e));
}

std::vector<std::string> TermHashTable::keys() const {
    std::vector<std::string> out;
    for (const auto& bucket : buckets_)
        for (const auto& e : bucket) out.push_back(e.first);
    return out;
}

}  // namespace docsearch