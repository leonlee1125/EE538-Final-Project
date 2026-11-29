#include "docsearch/IndexStore.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

// Reports a test failure with a descriptive message.
void require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

// Verifies that an operation throws the expected exception type.
template <typename Exception, typename Function>
void expectThrows(Function operation, std::string_view message) {
    try {
        operation();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error(std::string(message));
}

// Removes the temporary test file even if a test throws an exception.
class TemporaryFile {
public:
    TemporaryFile() {
        const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() / ("docsearch_persistence_" + std::to_string(timestamp) + ".idx");
    }

    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;

    ~TemporaryFile() {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    const std::filesystem::path& path() const {
        return path_;
    }

private:
    std::filesystem::path path_;
};

docsearch::IndexSnapshot makeSnapshot() {
    return {
        {{1, 3}, {2, 2}},
        {
            {"heap", {{1, 2}, {2, 1}}},
            {"queue", {{1, 1}}},
            {"sorting", {{2, 1}}},
        },
    };
}

void writeTextFile(
    const std::filesystem::path& file,
    std::string_view contents) {
    std::ofstream output(file, std::ios::out | std::ios::trunc);
    require(static_cast<bool>(output), "could not create test snapshot");

    output << contents;
    output.flush();
    require(static_cast<bool>(output), "could not write test snapshot");
}

// Verifies that two snapshots contain the same documents, terms, and postings.
void requireSnapshotsEqual(
    const docsearch::IndexSnapshot& expected,
    const docsearch::IndexSnapshot& actual) {
    require(actual.documents.size() == expected.documents.size(), "snapshot round trip changed the document count");
    require(actual.terms.size() == expected.terms.size(), "snapshot round trip changed the term count");

    for (std::size_t i = 0; i < expected.documents.size(); ++i) {
        require(actual.documents[i].doc_id == expected.documents[i].doc_id &&
                actual.documents[i].length == expected.documents[i].length, "snapshot round trip changed document data");
    }

    for (std::size_t i = 0; i < expected.terms.size(); ++i) {
        require(actual.terms[i].term == expected.terms[i].term, "snapshot round trip changed a term");
        require(actual.terms[i].postings.size() == expected.terms[i].postings.size(), "snapshot round trip changed a posting count");

        for (std::size_t j = 0; j < expected.terms[i].postings.size(); ++j) {
            const auto& expectedPosting = expected.terms[i].postings[j];
            const auto& actualPosting = actual.terms[i].postings[j];

            require(actualPosting.doc_id == expectedPosting.doc_id &&
                    actualPosting.term_frequency == expectedPosting.term_frequency, "snapshot round trip changed posting data");
        }
    }
}

// Test: Saving and reloading a snapshot must preserve all stored data.
void testRoundTrip(const std::filesystem::path& file) {
    const auto original = makeSnapshot();
    docsearch::saveIndex(file, original);

    const auto loaded = docsearch::loadIndex(file);
    requireSnapshotsEqual(original, loaded);
}

// Test: An empty index must be a valid snapshot and survive a round trip.
void testEmptySnapshot(const std::filesystem::path& file) {
    const docsearch::IndexSnapshot original;
    docsearch::saveIndex(file, original);

    const auto loaded = docsearch::loadIndex(file);
    requireSnapshotsEqual(original, loaded);
}

// Test: Loading a missing snapshot file must report an I/O error.
void testMissingFile(const std::filesystem::path& file) {
    std::error_code ignored;
    std::filesystem::remove(file, ignored);

    expectThrows<std::runtime_error>([&file]() { (void)docsearch::loadIndex(file); }, "loading a missing snapshot did not fail");
}

// Test: A snapshot with an invalid signature must be rejected.
void testInvalidHeader(const std::filesystem::path& file) {
    writeTextFile(file, "NOT_DOCSEARCH 1\nDOCUMENTS 0\nTERMS 0\n");

    expectThrows<std::runtime_error>([&file]() { (void)docsearch::loadIndex(file); }, "loading an invalid snapshot header did not fail");
}

// Test: A snapshot using an unsupported format version must be rejected.
void testUnsupportedVersion(const std::filesystem::path& file) {
    writeTextFile(file, "DOCSEARCH 2\nDOCUMENTS 0\nTERMS 0\n");

    expectThrows<std::runtime_error>([&file]() { (void)docsearch::loadIndex(file); }, "loading an unsupported snapshot version did not fail");
}

// Test: Negative numeric fields must not be accepted as unsigned values.
void testNegativeCount(const std::filesystem::path& file) {
    writeTextFile(file, "DOCSEARCH 1\nDOCUMENTS -1\nTERMS 0\n");

    expectThrows<std::runtime_error>([&file]() { (void)docsearch::loadIndex(file); }, "loading a negative record count did not fail");
}

// Test: A truncated document record must be rejected.
void testTruncatedDocument(const std::filesystem::path& file) {
    writeTextFile(file, "DOCSEARCH 1\nDOCUMENTS 1\n1\n");

    expectThrows<std::runtime_error>([&file]() { (void)docsearch::loadIndex(file); }, "loading a truncated document record did not fail");
}

// Test: A truncated posting record must be rejected.
void testTruncatedPosting(const std::filesystem::path& file) {
    writeTextFile(file, "DOCSEARCH 1\nDOCUMENTS 1\n1 1\nTERMS 1\n" "\"heap\" 1\n1\n");

    expectThrows<std::runtime_error>([&file]() { (void)docsearch::loadIndex(file); }, "loading a truncated posting record did not fail");
}

// Test: Non-whitespace data after the final record must be rejected.
void testTrailingData(const std::filesystem::path& file) {
    writeTextFile(file, "DOCSEARCH 1\nDOCUMENTS 0\nTERMS 0\nunexpected\n");

    expectThrows<std::runtime_error>([&file]() { (void)docsearch::loadIndex(file); }, "loading a snapshot with trailing data did not fail");
}

// Test: Saving duplicate document IDs must fail before writing the file.
void testDuplicateDocumentIds(const std::filesystem::path& file) {
    const docsearch::IndexSnapshot snapshot{
        {{1, 0}, {1, 0}},
        {},
    };

    expectThrows<std::invalid_argument>([&file, &snapshot]() { docsearch::saveIndex(file, snapshot); }, "saving duplicate document IDs did not fail");
}

// Test: Saving document ID zero must fail because IDs are positive.
void testZeroDocumentId(const std::filesystem::path& file) {
    const docsearch::IndexSnapshot snapshot{
        {{0, 0}},
        {},
    };

    expectThrows<std::invalid_argument>([&file, &snapshot]() { docsearch::saveIndex(file, snapshot); }, "saving document ID zero did not fail");
}

// Test: Saving a posting for an unknown document must fail.
void testUnknownPostingDocument(const std::filesystem::path& file) {
    const docsearch::IndexSnapshot snapshot{
        {},
        {{"heap", {{1, 1}}}},
    };

    expectThrows<std::invalid_argument>( [&file, &snapshot]() { docsearch::saveIndex(file, snapshot); },
        "saving a posting for an unknown document did not fail");
}

// Test: Saving a zero term frequency must fail.
void testZeroTermFrequency(const std::filesystem::path& file) {
    const docsearch::IndexSnapshot snapshot{
        {{1, 0}},
        {{"heap", {{1, 0}}}},
    };

    expectThrows<std::invalid_argument>(
        [&file, &snapshot]() { docsearch::saveIndex(file, snapshot); },
        "saving a zero term frequency did not fail");
}

// Test: Declared document lengths must equal their term-frequency sums.
void testMismatchedDocumentLength(const std::filesystem::path& file) {
    const docsearch::IndexSnapshot snapshot{
        {{1, 2}},
        {{"heap", {{1, 1}}}},
    };

    expectThrows<std::invalid_argument>(
        [&file, &snapshot]() { docsearch::saveIndex(file, snapshot); },
        "saving a mismatched document length did not fail");
}

}  // namespace

int main() {
    const TemporaryFile temporaryFile;
    const auto& file = temporaryFile.path();

    try {
        testRoundTrip(file);
        testEmptySnapshot(file);
        testMissingFile(file);
        testInvalidHeader(file);
        testUnsupportedVersion(file);
        testNegativeCount(file);
        testTruncatedDocument(file);
        testTruncatedPosting(file);
        testTrailingData(file);
        testDuplicateDocumentIds(file);
        testZeroDocumentId(file);
        testUnknownPostingDocument(file);
        testZeroTermFrequency(file);
        testMismatchedDocumentLength(file);

        std::cout << "Persistence tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Persistence test failed: "
                  << error.what() << '\n';
        return 1;
    }
}
