#include "docsearch/InvertedIndex.hpp"
#include "docsearch/Tokenizer.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace docsearch {

const std::vector<Posting>& InvertedIndex::postings(std::string_view term) const {
    static const std::vector<Posting> empty;
    const std::vector<Posting>* list = terms_.find(term);
    return list ? *list : empty;
}

std::size_t InvertedIndex::documentLength(DocId id) const {
    auto it = docs_.find(id);
    return it == docs_.end() ? 0 : it->second.length;
}

std::size_t InvertedIndex::documentCount() const {
    return docs_.size();
}

double InvertedIndex::averageDocumentLength() const {
    if (docs_.empty()) return 0.0;
    return static_cast<double>(totalLength_) / static_cast<double>(docs_.size());
}

void InvertedIndex::buildFromFolder(const std::string& folder) {
    std::vector<std::string> paths;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        if (entry.path().extension() == ".txt")
            paths.push_back(entry.path().string());
    }
    std::sort(paths.begin(), paths.end());

    for (const auto& p : paths) {
        std::ifstream in(p);
        std::stringstream buffer;
        buffer << in.rdbuf();
        addDocument(nextId_, buffer.str(), p);
    }
}

void InvertedIndex::addDocument(DocId id, const std::string& text, const std::string& path) {
    std::vector<std::string> tokens = tokenize(text);

    DocRecord info;
    info.path = path;
    info.length = tokens.size();
    for (const auto& word : tokens) info.termCounts[word]++;

    for (const auto& [word, count] : info.termCounts) {
        std::vector<Posting>& list = terms_.getOrCreate(word);
        list.push_back(Posting{id, count});
        std::sort(list.begin(), list.end(),
                  [](const Posting& a, const Posting& b) { return a.doc_id < b.doc_id; });
    }

    totalLength_ += info.length;
    docs_[id] = info;
    if (id >= nextId_) nextId_ = id + 1;
}

bool InvertedIndex::removeDocument(DocId id) {
    auto it = docs_.find(id);
    if (it == docs_.end()) return false;
    const DocRecord& info = it->second;

    for (const auto& entry : info.termCounts) {
        const std::string& word = entry.first;
        std::vector<Posting>* list = terms_.find(word);
        if (!list) continue;

        list->erase(std::remove_if(list->begin(), list->end(),
                        [id](const Posting& p) { return p.doc_id == id; }),
                    list->end());

        if (list->empty()) {
            terms_.erase(word);
        }
    }

    totalLength_ -= info.length;
    docs_.erase(it);
    return true;
}

bool InvertedIndex::replaceDocument(DocId id, const std::string& text) {
    auto it = docs_.find(id);
    if (it == docs_.end()) return false;
    std::string path = it->second.path;

    removeDocument(id);
    addDocument(id, text, path);
    return true;
}

bool InvertedIndex::checkInvariants() const {
    for (const auto& word : terms_.keys()) {
        const std::vector<Posting>& list = *terms_.find(word);
        for (std::size_t i = 1; i < list.size(); ++i) {
            if (list[i - 1].doc_id >= list[i].doc_id) return false;
        }
    }

    std::size_t sum = 0;
    for (const auto& entry : docs_) {
        sum += entry.second.length;
    }
    return sum == totalLength_;
}

void InvertedIndex::dump(std::ostream& out) const {
    auto words = terms_.keys();
    std::sort(words.begin(), words.end());
    for (const auto& w : words) {
        out << w;
        for (const auto& p : *terms_.find(w)) out << " " << p.doc_id << ":" << p.term_frequency;
        out << "\n";
    }
}

}  // namespace docsearch