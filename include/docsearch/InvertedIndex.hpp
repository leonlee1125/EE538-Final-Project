#pragma once

#include "IndexView.hpp"
#include "TermHashTable.hpp"
#include "Types.hpp"

#include <cstddef>
#include <ostream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace docsearch {

class InvertedIndex : public IndexView {
public:
    
    const std::vector<Posting>& postings(std::string_view term) const override;
    std::size_t documentLength(DocId id) const override;
    std::size_t documentCount() const override;
    double averageDocumentLength() const override;

    
    void buildFromFolder(const std::string& folder);
    void addDocument(DocId id, const std::string& text, const std::string& path = "");
    bool removeDocument(DocId id);
    bool replaceDocument(DocId id, const std::string& text);

    
    bool checkInvariants() const;
    void dump(std::ostream& out) const;

private:
    struct DocRecord {
        std::string path;
        std::size_t length = 0;                                   // number of tokens
        std::unordered_map<std::string, std::size_t> termCounts;  // term -> tf
    };

    std::unordered_map<DocId, DocRecord> docs_;
    TermHashTable terms_;
    std::size_t totalLength_ = 0;
    DocId nextId_ = 1;
};

}  // namespace docsearch