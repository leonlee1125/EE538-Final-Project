// Benchmark the production index/search API and an isolated selector model.
#include "docsearch/IndexStore.hpp"
#include "docsearch/InvertedIndex.hpp"
#include "docsearch/MinHeap.hpp"
#include "docsearch/SearchEngine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef __linux__
#include <sys/resource.h>
#endif

namespace {
using Clock = std::chrono::steady_clock;
using docsearch::DocId;
using docsearch::InvertedIndex;
using docsearch::SearchResult;
using docsearch::TopKMethod;
namespace fs = std::filesystem;
volatile double observed = 0.0;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Function>
double timed(Function function) {
    const auto start = Clock::now();
    function();
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void consume(const std::vector<SearchResult>& results) {
    observed = observed + static_cast<double>(results.size());
    if (!results.empty()) observed = observed + results.front().score;
}

void equivalent(const std::vector<SearchResult>& left,
                const std::vector<SearchResult>& right) {
    require(left.size() == right.size(), "Result counts differ");
    for (std::size_t i = 0; i < left.size(); ++i) {
        require(left[i].doc_id == right[i].doc_id, "Result IDs/order differ");
        require(std::isfinite(left[i].score) && std::isfinite(right[i].score),
                "Nonfinite BM25 score");
        require(std::abs(left[i].score - right[i].score) <=
                    1e-12 + 1e-10 * std::abs(right[i].score), "BM25 scores differ");
    }
}

long peakRssKiB() {
#ifdef __linux__
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0) return usage.ru_maxrss;
#endif
    return -1;
}

struct Recorder {
    std::size_t documents;
    unsigned repetition;
    std::uintmax_t indexBytes = 0;

    void row(const std::string& phase, const std::string& query,
             std::size_t k, const std::string& method, const std::string& workload,
             std::size_t operations, double milliseconds, std::size_t results) const {
        std::cout << documents << ',' << repetition << ',' << phase << ',' << query
                  << ',' << k << ',' << method << ',' << workload << ',' << operations
                  << ',' << milliseconds << ',' << milliseconds / operations
                  << ',' << results << ',' << peakRssKiB() << ',' << indexBytes << '\n';
    }
};

// A benchmark-only model of the production selector. This measures selection
// separately, with scoring excluded. It does not instrument production code.
struct Worse {
    bool operator()(const SearchResult& a, const SearchResult& b) const {
        return a.score != b.score ? a.score < b.score : a.doc_id > b.doc_id;
    }
};

std::vector<SearchResult> selectOnly(const std::vector<SearchResult>& candidates,
                                     std::size_t k, TopKMethod method) {
    if (method == TopKMethod::FullSort) {
        auto results = candidates;
        std::sort(results.begin(), results.end(), [](const auto& a, const auto& b) {
            return Worse{}(b, a);
        });
        if (results.size() > k) results.resize(k);
        return results;
    }
    docsearch::MinHeap<SearchResult, Worse> heap;
    for (const auto& candidate : candidates) {
        if (heap.size() < k) heap.push(candidate);
        else if (Worse{}(heap.top(), candidate)) {
            heap.pop();
            heap.push(candidate);
        }
    }
    std::vector<SearchResult> results;
    results.reserve(heap.size());
    while (!heap.empty()) {
        results.push_back(heap.top());
        heap.pop();
    }
    std::reverse(results.begin(), results.end());
    return results;
}

fs::path documentFile(const fs::path& corpus, std::size_t id) {
    std::ostringstream name;
    name << 'D' << std::setw(9) << std::setfill('0') << id << ".txt";
    return corpus / name.str();
}

struct Query {
    std::string name;
    std::vector<std::string> terms;
};

void run(const fs::path& corpus, const fs::path& work, unsigned repetition) {
    fs::create_directories(work);
    InvertedIndex index;
    std::cerr << "Building index: " << corpus << '\n';
    const double buildMs = timed([&] { index.buildFromFolder(corpus); });
    const auto count = index.documentCount();
    require(count > 0 && count < std::numeric_limits<DocId>::max(),
            "Corpus must be nonempty and leave an ID for update tests");
    require(index.checkInvariants(), "Index invariants failed after build");
    Recorder recorder{count, repetition};
    std::cout << "documents,repeat,phase,query,k,method,workload,operations,total_ms,"
                 "ms_per_op,result_count,process_peak_rss_kib,index_bytes\n";
    std::cout << std::setprecision(12);
    recorder.row("build", "none", 0, "index", "none", 1, buildMs, count);

    const fs::path snapshot = work / "index.txt";
    const double saveMs = timed([&] {
        docsearch::saveIndex(snapshot, index.exportSnapshot());
    });
    recorder.indexBytes = fs::file_size(snapshot);
    recorder.row("save", "none", 0, "index", "none", 1, saveMs, count);
    const auto beforeLoad = docsearch::searchTopK(index, {"common0", "common1"}, 100);
    index = InvertedIndex{};
    const double loadMs = timed([&] {
        index.restoreSnapshot(docsearch::loadIndex(snapshot));
    });
    require(index.documentCount() == count && index.checkInvariants(),
            "Index invariants failed after load");
    equivalent(beforeLoad, docsearch::searchTopK(index, {"common0", "common1"}, 100));
    recorder.row("load", "none", 0, "index", "none", 1, loadMs, count);

    const std::vector<Query> queries = {
        {"common", {"common0", "common1"}}, {"rare", {"rare0", "rare1"}}};
    std::vector<TopKMethod> methods = {TopKMethod::Heap, TopKMethod::FullSort};
    if (repetition % 2 == 0) std::reverse(methods.begin(), methods.end());
    const std::size_t batch = std::max<std::size_t>(10,
        std::min<std::size_t>(100, 100000 / count));
    for (const auto& query : queries) {
        std::cerr << "Measuring " << query.name << " query, " << count << " documents\n";
        auto all = docsearch::searchTopK(index, query.terms, count, TopKMethod::FullSort);
        require(all.size() == (query.name == "common" ? count : count / 100),
                "Unexpected candidate count: use generate_corpus.py data");
        const auto andResults = docsearch::searchAnd(index, query.terms);
        require(andResults.size() == (query.name == "common" ? count : count / 1000),
                "Unexpected AND match count");
        for (std::size_t i = 0; i < andResults.size(); ++i) {
            require(andResults[i] == (query.name == "common" ? i + 1 : (i + 1) * 1000),
                    "Unexpected AND document ID");
        }
        const double andMs = timed([&] {
            for (std::size_t i = 0; i < batch; ++i) {
                const auto result = docsearch::searchAnd(index, query.terms);
                observed = observed + static_cast<double>(result.size());
            }
        });
        recorder.row("and", query.name, 0, "intersection", "query_only",
                     batch, andMs, andResults.size());
        std::mt19937 shuffle(538);
        std::shuffle(all.begin(), all.end(), shuffle);
        for (const std::size_t k : {5u, 20u, 100u}) {
            const auto expected = docsearch::searchTopK(index, query.terms, k,
                                                       TopKMethod::FullSort);
            equivalent(expected, docsearch::searchTopK(index, query.terms, k));
            for (const auto method : methods) {
                const std::string name = method == TopKMethod::Heap ? "heap" : "full_sort";
                equivalent(expected, selectOnly(all, k, method));
                consume(docsearch::searchTopK(index, query.terms, k, method));
                const double searchMs = timed([&] {
                    for (std::size_t i = 0; i < batch; ++i)
                        consume(docsearch::searchTopK(index, query.terms, k, method));
                });
                recorder.row("search", query.name, k, name, "query_only",
                             batch, searchMs, expected.size());
                consume(selectOnly(all, k, method));
                const double selectionMs = timed([&] {
                    for (std::size_t i = 0; i < batch; ++i)
                        consume(selectOnly(all, k, method));
                });
                recorder.row("selection_model", query.name, k, name, "query_only",
                             batch, selectionMs, expected.size());
            }
        }
    }

    const fs::path replacement = work / "replacement.txt";
    {
        std::ofstream output(replacement);
        require(static_cast<bool>(output), "Cannot write replacement file");
        for (unsigned i = 0; i < 100; ++i) output << "common0 common1 ";
        output << "rare0 rare1\n";
        output.close();
        require(static_cast<bool>(output), "Failed writing replacement file");
    }
    const double initialAverage = index.averageDocumentLength();
    for (const auto& query : queries) {
        const auto baseline = docsearch::searchTopK(index, query.terms, 100);
        for (const unsigned updates : {0u, 10u}) {
            for (const auto method : methods) {
                const std::string name = method == TopKMethod::Heap ? "heap" : "full_sort";
                consume(docsearch::searchTopK(index, query.terms, 20, method));
                const double workloadMs = timed([&] {
                    for (unsigned operation = 0; operation < 100; ++operation) {
                        if (updates != 0 && operation % 10 == 9) {
                            const auto id = static_cast<DocId>((operation / 10) % count + 1);
                            index.replaceDocument(id, replacement);
                        } else consume(docsearch::searchTopK(index, query.terms, 20, method));
                    }
                });
                equivalent(docsearch::searchTopK(index, query.terms, 100, TopKMethod::Heap),
                           docsearch::searchTopK(index, query.terms, 100, TopKMethod::FullSort));
                recorder.row("workload", query.name, 20, name,
                             updates == 0 ? "query_only" : "updates_10pct",
                             100, workloadMs, 0);
                if (updates != 0) {
                    for (std::size_t id = 1; id <= std::min<std::size_t>(10, count); ++id)
                        index.replaceDocument(static_cast<DocId>(id), documentFile(corpus, id));
                }
                require(index.documentCount() == count && index.checkInvariants() &&
                            std::abs(index.averageDocumentLength() - initialAverage) < 1e-10,
                        "Index statistics not restored after workload");
                equivalent(baseline, docsearch::searchTopK(index, query.terms, 100));
            }
        }
    }

    const auto newId = static_cast<DocId>(count + 1);
    const double updateMs = timed([&] {
        for (unsigned i = 0; i < 10; ++i) {
            index.addDocument(newId, replacement);
            index.replaceDocument(newId, documentFile(corpus, 1));
            index.removeDocument(newId);
        }
    });
    require(index.documentCount() == count && index.checkInvariants(),
            "Index invariants failed after update cycles");
    recorder.row("update_cycle", "none", 0, "index", "add_replace_delete",
                 30, updateMs, 0);
    std::cout.flush();
    require(static_cast<bool>(std::cout), "Failed writing CSV output");
    std::cerr << "PASS: benchmark correctness checks, repeat " << repetition << '\n';
}
}  // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 4, "Usage: benchmark_search <corpus> <work-directory> <repeat>");
        std::size_t consumed = 0;
        const std::string argument = argv[3];
        const auto repetition = std::stoul(argument, &consumed);
        require(!argument.empty() && argument.front() != '-' && consumed == argument.size() &&
                    repetition > 0 && repetition <= std::numeric_limits<unsigned>::max(),
                "Repeat must be a positive unsigned integer");
        run(fs::absolute(argv[1]), fs::absolute(argv[2]), static_cast<unsigned>(repetition));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
