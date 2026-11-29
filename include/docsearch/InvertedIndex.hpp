#pragma once

#include "IndexView.hpp"
#include "TermHashTable.hpp"
#include "Types.hpp"

#include <cstddef>
#include <filesystem>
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

    void buildFromFolder(const std::filesystem::path& folder);
    void addDocument(DocId id, const std::filesystem::path& file);
    void replaceDocument(DocId id, const std::filesystem::path& file);
    void removeDocument(DocId id);

    IndexSnapshot exportSnapshot() const;
    void restoreSnapshot(const IndexSnapshot& snapshot);

    bool checkInvariants() const;
    void dump(std::ostream& out) const;

private:
    struct DocRecord {
        std::size_t length = 0;
        std::unordered_map<std::string, std::size_t> termCounts;
    };

    void indexText(DocId id, const std::string& text);
    void unindex(DocId id);

    std::unordered_map<DocId, DocRecord> docs_;
    TermHashTable terms_;
    std::size_t totalLength_ = 0;
};

}  // namespace docsearch