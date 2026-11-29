#include "docsearch/IndexStore.hpp"

#include <charconv>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace docsearch {
namespace {

constexpr std::uint32_t kSnapshotVersion = 1;

std::runtime_error snapshotError(
    const std::filesystem::path& file,
    const std::string& reason) {
    return std::runtime_error(
        "index snapshot '" + file.string() + "': " + reason);
}

// Reads an unsigned integer without accepting a leading minus sign.
// Formatted extraction into an unsigned type can otherwise accept "-1".
std::uint64_t readUnsignedInteger(
    std::istream& input,
    const std::filesystem::path& file,
    std::string_view errorMessage) {
    std::string token;
    if (!(input >> token)) throw snapshotError(file, std::string(errorMessage));

    std::uint64_t value = 0;
    const char* const begin = token.data();
    const char* const end = begin + token.size();
    const auto conversion = std::from_chars(begin, end, value);

    if (conversion.ec != std::errc{} || conversion.ptr != end) {
        throw snapshotError(file, std::string(errorMessage));
    }
    return value;
}

// Verifies that a snapshot is internally consistent before it is saved.
// The index performs the same semantic checks when restoring loaded data.
void validateSnapshot(const IndexSnapshot& snapshot) {
    // Check 1: Document IDs must be positive and unique.
    std::unordered_map<DocId, std::size_t> documentLengths;
    documentLengths.reserve(snapshot.documents.size());

    for (const auto& document : snapshot.documents) {
        if (document.doc_id == 0)
            throw std::invalid_argument("snapshot contains document ID zero");

        if (!documentLengths.emplace(document.doc_id, document.length).second)
            throw std::invalid_argument("snapshot contains duplicate document IDs");
    }

    // Check 2: Terms must be nonempty and unique.
    std::unordered_set<std::string> terms;
    terms.reserve(snapshot.terms.size());

    // Count the term frequencies for each document so they can be compared
    // with the declared document lengths after all postings are examined.
    std::unordered_map<DocId, std::size_t> countedLengths;
    countedLengths.reserve(snapshot.documents.size());

    for (const auto& term : snapshot.terms) {
        if (term.term.empty())
            throw std::invalid_argument("snapshot contains an empty term");

        if (!terms.insert(term.term).second)
            throw std::invalid_argument("snapshot contains duplicate terms");

        // Check 3: Each posting list must contain positive frequencies and strictly increasing document IDs.
        DocId previousId = 0;
        bool firstPosting = true;
        for (const auto& posting : term.postings) {
            if (posting.term_frequency == 0)
                throw std::invalid_argument("snapshot contains a zero term frequency");
            if (!firstPosting && posting.doc_id <= previousId)
                throw std::invalid_argument("snapshot postings must have unique, ascending document IDs");
            firstPosting = false;
            previousId = posting.doc_id;

            // Check 4: Every posting must refer to a known document.
            const auto document = documentLengths.find(posting.doc_id);
            if (document == documentLengths.end())
                throw std::invalid_argument("snapshot posting refers to an unknown document ID");

            // Check 5: Accumulating term frequencies must not overflow or exceed the document's declared length.
            auto& countedLength = countedLengths[posting.doc_id];
            if (posting.term_frequency > std::numeric_limits<std::size_t>::max() - countedLength)
                throw std::invalid_argument("snapshot document length overflows");

            countedLength += posting.term_frequency;
            if (countedLength > document->second)
                throw std::invalid_argument("snapshot term frequencies exceed a document length");
        }
    }

    // Check 6: The sum of all term frequencies must equal each document's declared length, including zero for an empty document.
    for (const auto& document : snapshot.documents) {
        const auto counted = countedLengths.find(document.doc_id);
        const std::size_t countedLength =
            counted == countedLengths.end() ? 0 : counted->second;

        if (countedLength != document.length)
            throw std::invalid_argument("snapshot term frequencies do not match a document length");
    }
}

}  // namespace

void saveIndex(
    const std::filesystem::path& file,
    const IndexSnapshot& snapshot) {
    validateSnapshot(snapshot);

    std::ofstream output(file, std::ios::out | std::ios::trunc);
    if (!output) throw snapshotError(file, "could not open file for writing");

    // Write 1) the file signature and format version, 2) the number of documents, and 3) each document ID and length.
    output << "DOCSEARCH " << kSnapshotVersion << '\n';
    output << "DOCUMENTS " << snapshot.documents.size() << '\n';
    for (const auto& document : snapshot.documents) {
        output << document.doc_id << ' ' << document.length << '\n';
    }

    // Write 4) the number of terms, 5) each term and posting count, and
    // 6) each posting's document ID and term frequency.
    output << "TERMS " << snapshot.terms.size() << '\n';
    for (const auto& term : snapshot.terms) {
        output << std::quoted(term.term) << ' ' << term.postings.size() << '\n';
        for (const auto& posting : term.postings)
            output << posting.doc_id << ' '<< posting.term_frequency << '\n';
    }

    output.flush();
    if (!output) throw snapshotError(file, "failed while writing snapshot");
}

IndexSnapshot loadIndex(const std::filesystem::path& file) {
    std::ifstream input(file);

    // Check 1: The snapshot file must exist and be readable.
    if (!input) throw snapshotError(file, "could not open file for reading");

    // Check 2: Read the file signature and supported format version.
    std::string marker;
    if (!(input >> marker) || marker != "DOCSEARCH") {
        throw snapshotError(file, "invalid file signature");
    }

    const std::uint64_t version = readUnsignedInteger(input, file, "invalid or missing snapshot version");
    if (version != kSnapshotVersion) {
        throw snapshotError(file, "unsupported snapshot version");
    }

    // Check 3: Read and validate the number of document records.
    IndexSnapshot snapshot;
    if (!(input >> marker) || marker != "DOCUMENTS") {
        throw snapshotError(file, "missing DOCUMENTS marker");
    }

    const std::uint64_t documentCount = readUnsignedInteger(input, file, "invalid document count");
    if (documentCount > snapshot.documents.max_size()) {
        throw snapshotError(file, "document count is too large");
    }

    // Check 4: Read each document record and verify its numeric ranges.
    for (std::uint64_t i = 0; i < documentCount; ++i) {
        const std::uint64_t id = readUnsignedInteger(input, file, "invalid or truncated document record");
        const std::uint64_t length = readUnsignedInteger(input, file, "invalid or truncated document record");

        if (id > std::numeric_limits<DocId>::max() ||
            length > std::numeric_limits<std::size_t>::max()) {
            throw snapshotError(file, "document record is outside the allowed range");
        }

        snapshot.documents.push_back({static_cast<DocId>(id), static_cast<std::size_t>(length)});
    }

    // Check 5: Read and validate the number of term records.
    if (!(input >> marker) || marker != "TERMS") {
        throw snapshotError(file, "missing TERMS marker");
    }

    const std::uint64_t termCount = readUnsignedInteger(input, file, "invalid term count");
    if (termCount > snapshot.terms.max_size()) {
        throw snapshotError(file, "term count is too large");
    }

    for (std::uint64_t i = 0; i < termCount; ++i) {
        // Check 6: Read a quoted term and its number of postings.
        input >> std::ws;
        if (input.peek() != '"') {
            throw snapshotError(file, "invalid or truncated term record");
        }

        TermEntry term;
        if (!(input >> std::quoted(term.term))) {
            throw snapshotError(file, "invalid or truncated term record");
        }

        const std::uint64_t postingCount = readUnsignedInteger(input, file, "invalid or truncated term record");
        if (postingCount > term.postings.max_size()) {
            throw snapshotError(file, "posting count is too large");
        }

        // Check 7: Read every posting and verify its numeric ranges.
        for (std::uint64_t j = 0; j < postingCount; ++j) {
            const std::uint64_t id = readUnsignedInteger(input, file, "invalid or truncated posting record");
            const std::uint64_t frequency = readUnsignedInteger(input, file, "invalid or truncated posting record");

            if (id > std::numeric_limits<DocId>::max() ||
                frequency > std::numeric_limits<std::size_t>::max()) {
                throw snapshotError(file, "posting record is outside the allowed range");
            }

            term.postings.push_back({static_cast<DocId>(id), static_cast<std::size_t>(frequency)});
        }

        snapshot.terms.push_back(std::move(term));
    }

    // Check 8: Whitespace is allowed after the final record, but no other
    // trailing data may appear in the snapshot.
    input >> std::ws;
    if (!input.eof()) throw snapshotError(file, "unexpected trailing data");

    return snapshot;
}

}  // namespace docsearch
