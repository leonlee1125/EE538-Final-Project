#include "docsearch/IndexStore.hpp"
#include "docsearch/InvertedIndex.hpp"
#include "docsearch/SearchEngine.hpp"
#include "docsearch/Tokenizer.hpp"

#include <charconv>
#include <cstddef>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace {

enum class CommandResult {
    Continue,
    Quit,
};

void printHelp(std::ostream& output) {
    output
        << "Commands:\n"
        << "  build <folder>              Build a new index from a folder of .txt files\n"
        << "  search --and <query>        Find documents containing every query term\n"
        << "  search --top <k> <query>    Show the k highest-ranked BM25 results\n"
        << "  add <id> <file>             Add a document with a new positive ID\n"
        << "  replace <id> <file>         Replace an existing document\n"
        << "  delete <id>                 Delete an existing document\n"
        << "  save <file>                 Save the current index\n"
        << "  load <file>                 Load and validate a saved index\n"
        << "  help                        Show this help message\n"
        << "  quit                        Exit the program\n"
        << "\n"
        << "Use double quotes around folders, files, or queries that contain spaces.\n";
}

void requireEndOfCommand(std::istringstream& input) {
    input >> std::ws;
    if (!input.eof()) {
        throw std::invalid_argument("too many arguments");
    }
}

std::string readArgument(std::istringstream& input, std::string_view name) {
    std::string value;
    if (!(input >> std::quoted(value))) {
        throw std::invalid_argument("missing or invalid " + std::string(name));
    }
    return value;
}

template <typename UnsignedInteger>
UnsignedInteger parsePositiveInteger(std::string_view text, std::string_view name) {
    static_assert(std::numeric_limits<UnsignedInteger>::is_integer &&
        !std::numeric_limits<UnsignedInteger>::is_signed,
        "parsePositiveInteger requires an unsigned integer type");

    unsigned long long value = 0;
    const char* const begin = text.data();
    const char* const end = begin + text.size();
    const auto conversion = std::from_chars(begin, end, value);

    if (text.empty() || conversion.ec != std::errc{} ||conversion.ptr != end || value == 0 ||
        value > static_cast<unsigned long long>(std::numeric_limits<UnsignedInteger>::max())) {
        throw std::invalid_argument(std::string(name) + " must be a positive integer in range");
    }

    return static_cast<UnsignedInteger>(value);
}

docsearch::DocId readDocumentId(std::istringstream& input) {
    return parsePositiveInteger<docsearch::DocId>(readArgument(input, "document ID"), "document ID");
}

std::filesystem::path readPath(std::istringstream& input, std::string_view name) {
    const std::string text = readArgument(input, name);
    if (text.empty())throw std::invalid_argument(std::string(name) + " cannot be empty");
        return std::filesystem::path(text);
}

void runSearch(std::istringstream& input, const docsearch::InvertedIndex& index, std::ostream& output) {
    const std::string mode = readArgument(input, "search mode");

    if (mode == "--and") {
        const std::string query = readArgument(input, "query");
        requireEndOfCommand(input);

        const auto terms = docsearch::tokenize(query);
        for (const docsearch::DocId id : docsearch::searchAnd(index, terms)) {
            output << id << '\n';
        }
        return;
    }

    if (mode == "--top") {
        const std::size_t k = parsePositiveInteger<std::size_t>(
            readArgument(input, "K"), "K");
        const std::string query = readArgument(input, "query");
        requireEndOfCommand(input);

        const auto terms = docsearch::tokenize(query);
        const auto results = docsearch::searchTopK(
            index, terms, k, docsearch::TopKMethod::Heap);

        for (const auto& result : results) {
            output << result.doc_id << ' ' << std::setprecision(17) << result.score << '\n';
        }
        return;
    }

    throw std::invalid_argument("search mode must be --and or --top");
}

CommandResult executeCommand(const std::string& line, docsearch::InvertedIndex& index, std::ostream& output) {
    std::istringstream input(line);
    std::string command;
    if (!(input >> command)) {
        return CommandResult::Continue;
    }

    if (command == "help") {
        requireEndOfCommand(input);
        printHelp(output);
        return CommandResult::Continue;
    }

    if (command == "quit") {
        requireEndOfCommand(input);
        return CommandResult::Quit;
    }

    if (command == "build") {
        const auto folder = readPath(input, "folder path");
        requireEndOfCommand(input);
        index.buildFromFolder(folder);
        output << "Index built from " << folder.string() << '\n';
        return CommandResult::Continue;
    }

    if (command == "search") {
        runSearch(input, index, output);
        return CommandResult::Continue;
    }

    if (command == "add") {
        const docsearch::DocId id = readDocumentId(input);
        const auto file = readPath(input, "document path");
        requireEndOfCommand(input);
        index.addDocument(id, file);
        output << "Document " << id << " added\n";
        return CommandResult::Continue;
    }

    if (command == "replace") {
        const docsearch::DocId id = readDocumentId(input);
        const auto file = readPath(input, "document path");
        requireEndOfCommand(input);
        index.replaceDocument(id, file);
        output << "Document " << id << " replaced\n";
        return CommandResult::Continue;
    }

    if (command == "delete") {
        const docsearch::DocId id = readDocumentId(input);
        requireEndOfCommand(input);
        index.removeDocument(id);
        output << "Document " << id << " deleted\n";
        return CommandResult::Continue;
    }

    if (command == "save") {
        const auto file = readPath(input, "snapshot path");
        requireEndOfCommand(input);
        docsearch::saveIndex(file, index.exportSnapshot());
        output << "Index saved to " << file.string() << '\n';
        return CommandResult::Continue;
    }

    if (command == "load") {
        const auto file = readPath(input, "snapshot path");
        requireEndOfCommand(input);

        // loadIndex parses the file. restoreSnapshot performs semantic
        // validation and changes the live index only after validation succeeds.
        const docsearch::IndexSnapshot snapshot = docsearch::loadIndex(file);
        index.restoreSnapshot(snapshot);
        output << "Index loaded from " << file.string() << '\n';
        return CommandResult::Continue;
    }

    throw std::invalid_argument("unknown command '" + command + "' (enter 'help' for usage)");
}

int runInteractive(std::istream& input, std::ostream& output, std::ostream& errors) {
    docsearch::InvertedIndex index;
    std::string line;

    output << "Local Document Search Engine\n" << "Enter 'help' to list commands.\n";

    while (true) {
        output << "docsearch> " << std::flush;
        if (!std::getline(input, line)) {
            if (input.bad()) {
                errors << "Error: failed while reading input\n";
                return 1;
            }
            output << '\n';
            return 0;
        }

        try {
            if (executeCommand(line, index, output) == CommandResult::Quit) {
                return 0;
            }
        } catch (const std::exception& error) {
            errors << "Error: " << error.what() << '\n';
        }
    }
}

}  // namespace

int main() {
    try {
        return runInteractive(std::cin, std::cout, std::cerr);
    } catch (const std::exception& error) {
        std::cerr << "Fatal error: " << error.what() << '\n';
        return 1;
    }
}