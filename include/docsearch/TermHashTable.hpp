#pragma once

#include "Types.hpp"

#include <cstddef>
#include <list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace docsearch {


class TermHashTable {
public:
    explicit TermHashTable(std::size_t buckets = 1024);

    std::vector<Posting>* find(std::string_view term);
    const std::vector<Posting>* find(std::string_view term) const;
    std::vector<Posting>& getOrCreate(const std::string& term);
    bool erase(std::string_view term);

    std::size_t size() const { return count_; }
    std::vector<std::string> keys() const;

private:
    using Entry = std::pair<std::string, std::vector<Posting>>;
    std::vector<std::list<Entry>> buckets_;
    std::size_t count_ = 0;

    std::size_t bucketIndex(std::string_view term) const;
    void rehash(std::size_t newBuckets);
};

}  // namespace docsearch
