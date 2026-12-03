#include "nativematcher.h"

#include <QCache>

#include <pcre2.h>

namespace GrayEngine {

namespace {

QString pcre2ErrorMessage(int errorCode) {
    PCRE2_UCHAR buffer[256] = {};
    const int length = pcre2_get_error_message(errorCode, buffer, 256);
    if (length < 0) return QStringLiteral("PCRE2 error %1").arg(errorCode);
    return QString::fromUtf16(reinterpret_cast<const ushort*>(buffer), length);
}

void failMatch(NativeMatchResult* result, NativeMatchFailure failure,
               const QString& error) {
    result->valid = false;
    result->matched = false;
    result->failure = failure;
    result->error = error;
}

} // namespace

struct NativeMatcher::CompiledPattern {
    ~CompiledPattern() { pcre2_code_free(code); }

    pcre2_code* code = nullptr;
    int captureCount = 0;
    QVector<QString> captureNames;
};

struct NativeMatcher::Impl {
    Impl() : cache(NativeMatcher::MaximumCacheEntries) {
        matchContext = pcre2_match_context_create(nullptr);
        if (matchContext) {
            limitsConfigured =
                pcre2_set_match_limit(matchContext,
                                      NativeMatcher::MaximumMatchOperations) == 0 &&
                pcre2_set_depth_limit(matchContext,
                                      NativeMatcher::MaximumBacktrackingDepth) == 0 &&
                pcre2_set_heap_limit(matchContext,
                                     NativeMatcher::MaximumMatchHeapKiB) == 0;
        }
    }

    ~Impl() { pcre2_match_context_free(matchContext); }

    QCache<QString, CompiledPattern> cache;
    pcre2_match_context* matchContext = nullptr;
    bool limitsConfigured = false;
};

QString nativeMatchFailureName(NativeMatchFailure failure) {
    switch (failure) {
    case NativeMatchFailure::None: return QStringLiteral("none");
    case NativeMatchFailure::PatternLength: return QStringLiteral("pattern_length");
    case NativeMatchFailure::InvalidPattern: return QStringLiteral("invalid_pattern");
    case NativeMatchFailure::InputLength: return QStringLiteral("input_length");
    case NativeMatchFailure::MatchLimit: return QStringLiteral("match_limit");
    case NativeMatchFailure::DepthLimit: return QStringLiteral("depth_limit");
    case NativeMatchFailure::HeapLimit: return QStringLiteral("heap_limit");
    case NativeMatchFailure::EngineError: return QStringLiteral("engine_error");
    }
    return QStringLiteral("engine_error");
}

NativeMatcher::NativeMatcher() : impl_(new Impl) {}
NativeMatcher::~NativeMatcher() = default;

const NativeMatcher::CompiledPattern* NativeMatcher::compiled(
        const QString& pattern, const NativeRegexOptions& nativeOptions,
        NativeMatchFailure* failure, QString* error) {
    if (failure) *failure = NativeMatchFailure::None;
    if (pattern.isEmpty() || pattern.size() > MaximumPatternLength) {
        if (failure) *failure = NativeMatchFailure::PatternLength;
        if (error) *error = QStringLiteral("pattern length must be between 1 and %1").arg(MaximumPatternLength);
        return nullptr;
    }
    int optionKey = 0;
    if (nativeOptions.caseInsensitive) optionKey |= 1;
    if (nativeOptions.dotAll) optionKey |= 2;
    if (nativeOptions.multiline) optionKey |= 4;
    if (nativeOptions.extended) optionKey |= 8;
    const QString key = QString::number(optionKey) + QLatin1Char('\n') + pattern;
    CompiledPattern* existing = impl_->cache.object(key);
    if (existing != nullptr) return existing;

    uint32_t compileOptions = PCRE2_UTF;
    if (nativeOptions.caseInsensitive) compileOptions |= PCRE2_CASELESS;
    if (nativeOptions.dotAll) compileOptions |= PCRE2_DOTALL;
    if (nativeOptions.multiline) compileOptions |= PCRE2_MULTILINE;
    if (nativeOptions.extended) compileOptions |= PCRE2_EXTENDED;
    int errorCode = 0;
    PCRE2_SIZE errorOffset = 0;
    pcre2_code* code = pcre2_compile(
        reinterpret_cast<PCRE2_SPTR>(pattern.utf16()),
        static_cast<PCRE2_SIZE>(pattern.size()),
        compileOptions,
        &errorCode,
        &errorOffset,
        nullptr);
    if (!code) {
        if (failure) *failure = NativeMatchFailure::InvalidPattern;
        if (error) *error = QStringLiteral("invalid regular expression at offset %1: %2")
                                .arg(static_cast<qulonglong>(errorOffset))
                                .arg(pcre2ErrorMessage(errorCode));
        return nullptr;
    }

    std::unique_ptr<CompiledPattern> expression(new CompiledPattern);
    expression->code = code;
    uint32_t captureCount = 0;
    if (pcre2_pattern_info(code, PCRE2_INFO_CAPTURECOUNT, &captureCount) != 0) {
        if (failure) *failure = NativeMatchFailure::EngineError;
        if (error) *error = QStringLiteral("unable to inspect compiled regular expression");
        return nullptr;
    }
    expression->captureCount = static_cast<int>(captureCount);
    expression->captureNames.resize(expression->captureCount + 1);

    uint32_t nameCount = 0;
    uint32_t nameEntrySize = 0;
    PCRE2_SPTR nameTable = nullptr;
    if (pcre2_pattern_info(code, PCRE2_INFO_NAMECOUNT, &nameCount) != 0 ||
        pcre2_pattern_info(code, PCRE2_INFO_NAMEENTRYSIZE, &nameEntrySize) != 0 ||
        pcre2_pattern_info(code, PCRE2_INFO_NAMETABLE, &nameTable) != 0) {
        if (failure) *failure = NativeMatchFailure::EngineError;
        if (error) *error = QStringLiteral("unable to inspect named regular-expression captures");
        return nullptr;
    }
    for (uint32_t entry = 0; entry < nameCount; ++entry) {
        const int captureIndex = static_cast<int>(nameTable[0]);
        int nameLength = 0;
        while (nameLength + 1 < static_cast<int>(nameEntrySize) &&
               nameTable[nameLength + 1] != 0) {
            ++nameLength;
        }
        if (captureIndex >= 0 && captureIndex < expression->captureNames.size()) {
            expression->captureNames[captureIndex] = QString::fromUtf16(
                reinterpret_cast<const ushort*>(nameTable + 1), nameLength);
        }
        nameTable += nameEntrySize;
    }

    CompiledPattern* inserted = expression.release();
    impl_->cache.insert(key, inserted);
    return inserted;
}

bool NativeMatcher::validate(const QString& pattern, bool caseInsensitive, QString* error) {
    NativeRegexOptions options;
    options.caseInsensitive = caseInsensitive;
    return validate(pattern, options, error);
}

bool NativeMatcher::validate(const QString& pattern, const NativeRegexOptions& options,
                             QString* error) {
    NativeMatchFailure failure = NativeMatchFailure::None;
    return compiled(pattern, options, &failure, error) != nullptr;
}

NativeMatchResult NativeMatcher::match(const QString& pattern, const QString& input,
                                       bool caseInsensitive) {
    NativeRegexOptions options;
    options.caseInsensitive = caseInsensitive;
    return match(pattern, input, options);
}

NativeMatchResult NativeMatcher::match(const QString& pattern, const QString& input,
                                       const NativeRegexOptions& options) {
    NativeMatchResult result;
    if (input.size() > MaximumInputLength) {
        failMatch(&result, NativeMatchFailure::InputLength,
                  QStringLiteral("input exceeds %1 characters").arg(MaximumInputLength));
        return result;
    }
    const CompiledPattern* expression = compiled(
        pattern, options, &result.failure, &result.error);
    if (!expression) return result;

    if (!impl_->matchContext || !impl_->limitsConfigured) {
        failMatch(&result, NativeMatchFailure::EngineError,
                  QStringLiteral("regular expression limits are unavailable"));
        return result;
    }
    pcre2_match_data* matchData = pcre2_match_data_create_from_pattern(
        expression->code, nullptr);
    if (!matchData) {
        failMatch(&result, NativeMatchFailure::EngineError,
                  QStringLiteral("unable to allocate regular expression match data"));
        return result;
    }

    const int matchCode = pcre2_match(
        expression->code,
        reinterpret_cast<PCRE2_SPTR>(input.utf16()),
        static_cast<PCRE2_SIZE>(input.size()),
        0,
        0,
        matchData,
        impl_->matchContext);
    if (matchCode == PCRE2_ERROR_NOMATCH) {
        pcre2_match_data_free(matchData);
        result.valid = true;
        result.failure = NativeMatchFailure::None;
        return result;
    }
    if (matchCode < 0) {
        NativeMatchFailure failure = NativeMatchFailure::EngineError;
        QString message = QStringLiteral("regular expression engine error: %1")
                              .arg(pcre2ErrorMessage(matchCode));
        if (matchCode == PCRE2_ERROR_MATCHLIMIT) {
            failure = NativeMatchFailure::MatchLimit;
            message = QStringLiteral("regular expression match limit exceeded");
        } else if (matchCode == PCRE2_ERROR_DEPTHLIMIT) {
            failure = NativeMatchFailure::DepthLimit;
            message = QStringLiteral("regular expression depth limit exceeded");
        } else if (matchCode == PCRE2_ERROR_HEAPLIMIT) {
            failure = NativeMatchFailure::HeapLimit;
            message = QStringLiteral("regular expression heap limit exceeded");
        }
        pcre2_match_data_free(matchData);
        failMatch(&result, failure, message);
        return result;
    }

    result.valid = true;
    result.matched = true;
    result.failure = NativeMatchFailure::None;
    PCRE2_SIZE* offsets = pcre2_get_ovector_pointer(matchData);
    for (int index = 0; index <= expression->captureCount; ++index) {
        const PCRE2_SIZE start = offsets[index * 2];
        const PCRE2_SIZE end = offsets[index * 2 + 1];
        const bool captured = start != PCRE2_UNSET && end != PCRE2_UNSET;
        result.captureMatched.append(captured);
        result.captures.append(captured
            ? input.mid(static_cast<int>(start), static_cast<int>(end - start))
            : QString());
        if (captured && !expression->captureNames.value(index).isEmpty()) {
            result.namedCaptures.insert(expression->captureNames.at(index),
                                        result.captures.at(index));
        }
    }
    result.start = static_cast<int>(offsets[0]);
    result.length = static_cast<int>(offsets[1] - offsets[0]);
    pcre2_match_data_free(matchData);
    return result;
}

int NativeMatcher::cacheSize() const {
    return impl_->cache.size();
}

} // namespace GrayEngine
