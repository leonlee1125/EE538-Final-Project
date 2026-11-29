#include "docsearch/InvertedIndex.hpp"
#include "docsearch/SearchEngine.hpp"

#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

using namespace docsearch;

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// Convert a snapshot into comparable text.
std::string fingerprint(const IndexSnapshot& snapshot) {
    std::ostringstream out;

    for (const auto& doc : snapshot.documents) {
        out << "DOC " << doc.doc_id << " " << doc.length << "\n";
    }

    for (const auto& term : snapshot.terms) {
        out << "TERM " << term.term << "\n";
        for (const auto& posting : term.postings) {
            out << posting.doc_id << " "
                << posting.term_frequency << "\n";
        }
    }

    return out.str();
}

void expectRejected(
    InvertedIndex& index,
    const IndexSnapshot& invalid,
    const std::string& expectedMessage) {

    const auto before = fingerprint(index.exportSnapshot());
    const auto scoresBefore = searchTopK(index, {"heap"}, 5);

    bool rejected = false;

    try {
        index.restoreSnapshot(invalid);
    } catch (const std::invalid_argument& error) {
        rejected = true;
        require(
            std::string(error.what()).find(expectedMessage)
                != std::string::npos,
            "Unexpected rejection reason: " + std::string(error.what()));
    }

    require(rejected, "Invalid snapshot was accepted");

    require(
        fingerprint(index.exportSnapshot()) == before,
        "Failed restore changed the original snapshot");

    require(index.documentCount() == 1, "Document count changed");
    require(index.documentLength(7) == 2, "Document length changed");
    require(index.averageDocumentLength() == 2.0, "Average length changed");
    require(index.checkInvariants(), "Index invariants failed");

    require(
        searchAnd(index, {"heap"}) == std::vector<DocId>{7},
        "AND results changed after failed restore");

    const auto scoresAfter = searchTopK(index, {"heap"}, 5);

    require(
        scoresBefore.size() == 1 && scoresAfter.size() == 1,
        "BM25 result count changed");

    require(
        scoresBefore[0].doc_id == scoresAfter[0].doc_id &&
        scoresBefore[0].score == scoresAfter[0].score,
        "BM25 results changed after failed restore");
}

int main() {
    try {
        const auto maximum =
            std::numeric_limits<std::size_t>::max();

        InvertedIndex index;

        const IndexSnapshot original{
            {{7, 2}},
            {{"heap", {{7, 2}}}},
        };

        index.restoreSnapshot(original);
        require(
            fingerprint(index.exportSnapshot()) == fingerprint(original),
            "Valid snapshot was not restored correctly");
        std::cout << "PASS: valid snapshot\n";

        // Each document is consistent, but their total length overflows.
        const IndexSnapshot totalOverflow{
            {{1, maximum}, {2, 1}},
            {{"heap", {{1, maximum}, {2, 1}}}},
        };
        expectRejected(
            index, totalOverflow,
            "total document length overflows");
        std::cout << "PASS: total length overflow rejected\n";

        // A single document's term-frequency sum overflows.
        const IndexSnapshot frequencyOverflow{
            {{1, maximum}},
            {
                {"a", {{1, maximum}}},
                {"b", {{1, 1}}},
            },
        };
        expectRejected(
            index, frequencyOverflow,
            "term-frequency sum overflows");
        std::cout << "PASS: term-frequency overflow rejected\n";

        // The sum fits in size_t but exceeds the declared length.
        const IndexSnapshot excessiveFrequency{
            {{1, 1}},
            {{"heap", {{1, 2}}}},
        };
        expectRejected(
            index, excessiveFrequency,
            "exceed a document length");
        std::cout << "PASS: excessive term frequency rejected\n";

        // The exact upper boundary should still be accepted.
        InvertedIndex boundary;
        boundary.restoreSnapshot(IndexSnapshot{
            {{1, maximum}},
            {{"heap", {{1, maximum}}}},
        });
        require(
            boundary.documentLength(1) == maximum &&
            boundary.checkInvariants(),
            "Valid upper boundary was not preserved");
        std::cout << "PASS: exact upper boundary accepted\n";

        std::cout << "All snapshot validation tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << "\n";
        return 1;
    }
}