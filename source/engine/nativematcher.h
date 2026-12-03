#ifndef GRAYDR_ENGINE_NATIVEMATCHER_H
#define GRAYDR_ENGINE_NATIVEMATCHER_H

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

namespace GrayEngine {

struct NativeRegexOptions {
    bool caseInsensitive = false;
    bool dotAll = false;
    bool multiline = false;
    bool extended = false;
};

enum class NativeMatchFailure {
    None,
    PatternLength,
    InvalidPattern,
    InputLength,
    MatchLimit,
    DepthLimit,
    HeapLimit,
    EngineError
};

QString nativeMatchFailureName(NativeMatchFailure failure);

struct NativeMatchResult {
    bool valid = false;
    bool matched = false;
    NativeMatchFailure failure = NativeMatchFailure::None;
    QString error;
    QStringList captures;
    QVector<bool> captureMatched;
    QHash<QString, QString> namedCaptures;
    int start = -1;
    int length = -1;
};

class NativeMatcher {
public:
    static constexpr int MaximumPatternLength = 4096;
    static constexpr int MaximumInputLength = 1024 * 1024;
    static constexpr int MaximumCacheEntries = 256;
    static constexpr unsigned int MaximumMatchOperations = 100000;
    static constexpr unsigned int MaximumBacktrackingDepth = 1000;
    static constexpr unsigned int MaximumMatchHeapKiB = 8192;

    NativeMatcher();
    ~NativeMatcher();

    NativeMatcher(const NativeMatcher&) = delete;
    NativeMatcher& operator=(const NativeMatcher&) = delete;

    bool validate(const QString& pattern, bool caseInsensitive, QString* error = nullptr);
    bool validate(const QString& pattern, const NativeRegexOptions& options,
                  QString* error = nullptr);
    NativeMatchResult match(const QString& pattern, const QString& input,
                            bool caseInsensitive = false);
    NativeMatchResult match(const QString& pattern, const QString& input,
                            const NativeRegexOptions& options);
    int cacheSize() const;

private:
    struct CompiledPattern;
    struct Impl;

    const CompiledPattern* compiled(const QString& pattern,
                                    const NativeRegexOptions& options,
                                    NativeMatchFailure* failure,
                                    QString* error);
    std::unique_ptr<Impl> impl_;
};

} // namespace GrayEngine

#endif // GRAYDR_ENGINE_NATIVEMATCHER_H
