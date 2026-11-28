#include "docsearch/SearchEngine.hpp"

#include <algorithm>
#include <exception>
#include <iomanip>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace docsearch;

// Test adapter. This is not the production inverted index.
class TestIndex : public IndexView {
public:
    void read(std::istream& input) {
        std::size_t count;
        if (!(input >> count)) {
            throw std::runtime_error("Missing document count");
        }

        for (std::size_t i = 0; i < count; ++i) {
            DocId id;
            std::size_t length;

            if (!(input >> id >> length)) {
                throw std::runtime_error("Invalid document header");
            }
            if (lengths_.count(id) != 0) {
                throw std::runtime_error("Duplicate document ID");
            }

            lengths_[id] = length;
            total_length_ += length;

            std::map<std::string, std::size_t> frequencies;
            for (std::size_t j = 0; j < length; ++j) {
                std::string term;
                if (!(input >> term)) {
                    throw std::runtime_error("Missing document token");
                }
                ++frequencies[term];
            }

            for (const auto& entry : frequencies) {
                postings_[entry.first].push_back({id, entry.second});
            }
        }

        for (auto& entry : postings_) {
            auto& list = entry.second;
            std::sort(list.begin(), list.end(),
                      [](const Posting& a, const Posting& b) {
                          return a.doc_id < b.doc_id;
                      });
        }
    }

    const std::vector<Posting>& postings(
        std::string_view term) const override {
        auto it = postings_.find(std::string(term));
        return it == postings_.end() ? empty_ : it->second;
    }

    std::size_t documentLength(DocId id) const override {
        return lengths_.at(id);
    }

    std::size_t documentCount() const override {
        return lengths_.size();
    }

    double averageDocumentLength() const override {
        return lengths_.empty()
            ? 0.0
            : static_cast<double>(total_length_) / lengths_.size();
    }

private:
    std::map<DocId, std::size_t> lengths_;
    std::map<std::string, std::vector<Posting>> postings_;
    std::vector<Posting> empty_;
    std::size_t total_length_ = 0;
};

int main(int argc, char* argv[]) {
    try {
        if (argc != 2) {
            throw std::runtime_error("Usage: search_driver and|heap|sort");
        }

        const std::string mode = argv[1];
        if (mode != "and" && mode != "heap" && mode != "sort") {
            throw std::runtime_error("Unknown search mode");
        }

        TestIndex index;
        index.read(std::cin);

        std::size_t k;
        std::size_t query_count;
        if (!(std::cin >> k >> query_count)) {
            throw std::runtime_error("Missing query header");
        }

        std::vector<std::string> terms(query_count);
        for (auto& term : terms) {
            if (!(std::cin >> term)) {
                throw std::runtime_error("Missing query token");
            }
        }

        std::cout << std::setprecision(17) << "[";

        if (mode == "and") {
            const auto results = searchAnd(index, terms);
            for (std::size_t i = 0; i < results.size(); ++i) {
                if (i != 0) std::cout << ",";
                std::cout << results[i];
            }
        } else {
            const auto method = mode == "heap"
                ? TopKMethod::Heap
                : TopKMethod::FullSort;

            const auto results = searchTopK(index, terms, k, method);
            for (std::size_t i = 0; i < results.size(); ++i) {
                if (i != 0) std::cout << ",";
                std::cout << "{\"doc_id\":" << results[i].doc_id
                          << ",\"score\":" << results[i].score << "}";
            }
        }

        std::cout << "]\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}