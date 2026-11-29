#include "docsearch/InvertedIndex.hpp"
#include "docsearch/Tokenizer.hpp"

#include <limits>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace docsearch {
namespace {

std::string readFile(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("could not open document '" + file.string() + "'");
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

}  // namespace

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

void InvertedIndex::buildFromFolder(const std::filesystem::path& folder) {
    if (!std::filesystem::is_directory(folder)) {
        throw std::runtime_error("'" + folder.string() + "' is not a folder");
    }

    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        if (entry.is_regular_file() && entry.path().extension() == ".txt")
            paths.push_back(entry.path());
    }
    std::sort(paths.begin(), paths.end());

    InvertedIndex fresh;
    DocId id = 1;
    for (const auto& p : paths) {
        fresh.indexText(id++, readFile(p));
    }
    *this = std::move(fresh);
}

void InvertedIndex::addDocument(DocId id, const std::filesystem::path& file) {
    if (id == 0) throw std::invalid_argument("document ID must be positive");
    if (docs_.count(id)) {
        throw std::invalid_argument("document " + std::to_string(id) + " already exists");
    }
    indexText(id, readFile(file));
}

void InvertedIndex::replaceDocument(DocId id, const std::filesystem::path& file) {
    if (!docs_.count(id)) {
        throw std::invalid_argument("document " + std::to_string(id) + " does not exist");
    }
    std::string text = readFile(file);
    unindex(id);
    indexText(id, text);
}

void InvertedIndex::removeDocument(DocId id) {
    if (!docs_.count(id)) {
        throw std::invalid_argument("document " + std::to_string(id) + " does not exist");
    }
    unindex(id);
}

void InvertedIndex::indexText(DocId id, const std::string& text) {
    std::vector<std::string> tokens = tokenize(text);

    DocRecord info;
    info.length = tokens.size();
    for (const auto& word : tokens) info.termCounts[word]++;

    for (const auto& [word, count] : info.termCounts) {
        std::vector<Posting>& list = terms_.getOrCreate(word);
        if (list.empty() || list.back().doc_id < id) {
            list.push_back(Posting{id, count});
        } else {
            auto pos = std::lower_bound(list.begin(), list.end(), id,
                [](const Posting& p, DocId target) { return p.doc_id < target; });
            list.insert(pos, Posting{id, count});
        }
    }

    totalLength_ += info.length;
    docs_[id] = std::move(info);
}

void InvertedIndex::unindex(DocId id) {
    auto it = docs_.find(id);
    const DocRecord& info = it->second;

    for (const auto& entry : info.termCounts) {
        const std::string& word = entry.first;
        std::vector<Posting>* list = terms_.find(word);
        if (!list) continue;

        auto pos = std::lower_bound(list->begin(), list->end(), id,
            [](const Posting& p, DocId target) { return p.doc_id < target; });
        if (pos != list->end() && pos->doc_id == id) list->erase(pos);

        if (list->empty()) {
            terms_.erase(word);
        }
    }

    totalLength_ -= info.length;
    docs_.erase(it);
}

IndexSnapshot InvertedIndex::exportSnapshot() const {
    IndexSnapshot snapshot;

    snapshot.documents.reserve(docs_.size());
    for (const auto& [id, info] : docs_) {
        snapshot.documents.push_back(DocumentInfo{id, info.length});
    }
    std::sort(snapshot.documents.begin(), snapshot.documents.end(),
              [](const DocumentInfo& a, const DocumentInfo& b) { return a.doc_id < b.doc_id; });

    std::vector<std::string> words = terms_.keys();
    std::sort(words.begin(), words.end());
    snapshot.terms.reserve(words.size());
    for (const auto& w : words) {
        snapshot.terms.push_back(TermEntry{w, *terms_.find(w)});
    }
    return snapshot;
}

void InvertedIndex::restoreSnapshot(const IndexSnapshot& snapshot) {
    InvertedIndex fresh;

    for (const auto& doc : snapshot.documents) {
        if (doc.doc_id == 0)
            throw std::invalid_argument("snapshot contains document ID zero");
        if (!fresh.docs_.emplace(doc.doc_id, DocRecord{doc.length, {}}).second)
            throw std::invalid_argument("snapshot contains duplicate document IDs");
        if (doc.length > std::numeric_limits<std::size_t>::max() - fresh.totalLength_) {
            throw std::invalid_argument("snapshot total document length overflows");
        }
        fresh.totalLength_ += doc.length;
    }

    std::unordered_map<DocId, std::size_t> counted;
    std::unordered_set<std::string> seenTerms;

    for (const auto& entry : snapshot.terms) {
        if (entry.term.empty())
            throw std::invalid_argument("snapshot contains an empty term");
        if (!seenTerms.insert(entry.term).second)
            throw std::invalid_argument("snapshot contains duplicate terms");
        if (entry.postings.empty())
            throw std::invalid_argument("snapshot contains a term with no postings");

        for (std::size_t i = 0; i < entry.postings.size(); ++i) {
            const Posting& p = entry.postings[i];
            if (p.term_frequency == 0)
                throw std::invalid_argument("snapshot contains a zero term frequency");
            if (i > 0 && entry.postings[i - 1].doc_id >= p.doc_id)
                throw std::invalid_argument("snapshot postings must have unique, ascending document IDs");

            auto doc = fresh.docs_.find(p.doc_id);
            if (doc == fresh.docs_.end())
                throw std::invalid_argument("snapshot posting refers to an unknown document ID");

            doc->second.termCounts[entry.term] = p.term_frequency;
            auto& countedLength = counted[p.doc_id];
            if (p.term_frequency >
                std::numeric_limits<std::size_t>::max() - countedLength) {
                throw std::invalid_argument(
                    "snapshot document term-frequency sum overflows");
            }
            countedLength += p.term_frequency;

            if (countedLength > doc->second.length) {
                throw std::invalid_argument(
                    "snapshot term frequencies exceed a document length");
            }
        }
        fresh.terms_.getOrCreate(entry.term) = entry.postings;
    }

    for (const auto& [id, info] : fresh.docs_) {
        auto c = counted.find(id);
        const std::size_t sum = c == counted.end() ? 0 : c->second;
        if (sum != info.length)
            throw std::invalid_argument("snapshot term frequencies do not match a document length");
    }

    *this = std::move(fresh);
}

bool InvertedIndex::checkInvariants() const {
    for (const auto& word : terms_.keys()) {
        const std::vector<Posting>& list = *terms_.find(word);
        if (list.empty()) return false;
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