#include "gamedataservice.h"

namespace GrayEngine {
namespace {

GameDataValidationResult accepted() {
    GameDataValidationResult result;
    result.valid = true;
    result.error = GameDataError::None;
    return result;
}

GameDataValidationResult rejected(const QString &diagnostic,
                                  GameDataError error = GameDataError::InvalidQuery) {
    GameDataValidationResult result;
    result.error = error;
    result.diagnostic = diagnostic;
    return result;
}

bool containsControl(const QString &value) {
    for (const QChar character : value) {
        if (character.unicode() < 0x20 || character.unicode() == 0x7f)
            return true;
    }
    return false;
}

bool validText(const QString &value, int maximumUtf8Bytes,
               bool allowEmpty) {
    if ((!allowEmpty && value.isEmpty()) || value != value.trimmed())
        return false;
    if (containsControl(value))
        return false;
    return value.toUtf8().size() <= maximumUtf8Bytes;
}

qint64 stringBytes(const SpellRecord &spell) {
    return spell.name.toUtf8().size()
            + spell.abbreviation.toUtf8().size()
            + spell.skill.toUtf8().size()
            + spell.manaType.toUtf8().size()
            + spell.preparation.toUtf8().size()
            + spell.guild.toUtf8().size();
}

GameDataValidationResult validateRecord(
        const SpellRecord &spell, const GameDataQueryLimits &limits) {
    if (!validText(spell.name, limits.maximumLookupUtf8Bytes, false)) {
        return rejected(QStringLiteral("Spell result has an invalid canonical name."),
                        GameDataError::CorruptPack);
    }
    const QStringList fields = {
        spell.abbreviation, spell.skill, spell.manaType,
        spell.preparation, spell.guild
    };
    for (const QString &field : fields) {
        if (!validText(field, limits.maximumRecordFieldUtf8Bytes, true)) {
            return rejected(QStringLiteral("Spell result has an invalid text field."),
                            GameDataError::CorruptPack);
        }
    }
    const QList<int> optionalIntegers = {
        spell.baseMana, spell.minimumMana, spell.maximumMana,
        spell.minimumRank, spell.maximumRank
    };
    for (int value : optionalIntegers) {
        if (value < -1) {
            return rejected(QStringLiteral("Spell result has an invalid numeric field."),
                            GameDataError::CorruptPack);
        }
    }
    if (spell.minimumMana >= 0 && spell.maximumMana >= 0 &&
            spell.minimumMana > spell.maximumMana) {
        return rejected(QStringLiteral("Spell result has an invalid mana range."),
                        GameDataError::CorruptPack);
    }
    if (spell.minimumRank >= 0 && spell.maximumRank >= 0 &&
            spell.minimumRank > spell.maximumRank) {
        return rejected(QStringLiteral("Spell result has an invalid rank range."),
                        GameDataError::CorruptPack);
    }
    return accepted();
}

int compareNames(const QString &left, const QString &right) {
    const int folded = QString::compare(left, right, Qt::CaseInsensitive);
    return folded == 0 ? QString::compare(left, right, Qt::CaseSensitive) : folded;
}

} // namespace

qint64 SpellPageResult::retainedUtf8Bytes() const {
    qint64 bytes = continuation.size();
    for (const SpellRecord &spell : spells)
        bytes += stringBytes(spell) + 64;
    return bytes;
}

GameDataValidationResult GameDataQueryPolicy::validate(
        const SpellLookupQuery &query, const GameDataQueryLimits &limits) {
    if (limits.maximumLookupUtf8Bytes <= 0 ||
            !validText(query.term, limits.maximumLookupUtf8Bytes, false)) {
        return rejected(QStringLiteral(
                "Spell lookup must be trimmed printable text within the lookup bound."));
    }
    return accepted();
}

GameDataValidationResult GameDataQueryPolicy::validate(
        const SpellPageQuery &query, const GameDataQueryLimits &limits) {
    if (limits.maximumFilterUtf8Bytes <= 0 ||
            limits.maximumContinuationBytes < 0 ||
            limits.maximumPageRows <= 0 ||
            limits.maximumPageUtf8Bytes <= 0) {
        return rejected(QStringLiteral("Game-data query limits are invalid."));
    }
    const QStringList filters = {
        query.namePrefix, query.skill, query.guild, query.manaType
    };
    for (const QString &filter : filters) {
        if (!validText(filter, limits.maximumFilterUtf8Bytes, true)) {
            return rejected(QStringLiteral(
                    "Spell filters must be trimmed printable text within the filter bound."));
        }
    }
    if (query.limit <= 0 || query.limit > limits.maximumPageRows) {
        return rejected(QStringLiteral("Spell page size exceeds its bound."));
    }
    if (query.continuation.size() > limits.maximumContinuationBytes ||
            query.continuation.contains('\0')) {
        return rejected(QStringLiteral("Spell continuation token is invalid."));
    }
    return accepted();
}

GameDataValidationResult GameDataQueryPolicy::validate(
        const SpellLookupResult &result, const SpellLookupQuery &query,
        const GameDataQueryLimits &limits) {
    const GameDataValidationResult queryValidation = validate(query, limits);
    if (!queryValidation.valid)
        return queryValidation;
    if (!result.ok()) {
        if (result.found) {
            return rejected(QStringLiteral(
                    "A failed spell lookup must not carry a record."),
                    GameDataError::CorruptPack);
        }
        return accepted();
    }
    if (!result.found)
        return accepted();
    const GameDataValidationResult recordValidation =
            validateRecord(result.spell, limits);
    if (!recordValidation.valid)
        return recordValidation;
    if (stringBytes(result.spell) + 64 >
            limits.maximumLookupResultUtf8Bytes) {
        return rejected(QStringLiteral("Spell lookup result exceeds its byte bound."),
                        GameDataError::ResultTooLarge);
    }
    return accepted();
}

GameDataValidationResult GameDataQueryPolicy::validate(
        const SpellPageResult &result, const SpellPageQuery &query,
        const GameDataQueryLimits &limits) {
    const GameDataValidationResult queryValidation = validate(query, limits);
    if (!queryValidation.valid)
        return queryValidation;

    if (!result.ok()) {
        if (!result.spells.isEmpty() || result.hasMore ||
                !result.continuation.isEmpty()) {
            return rejected(QStringLiteral(
                    "A failed spell page must not carry partial records."),
                    GameDataError::CorruptPack);
        }
        return accepted();
    }
    if (result.spells.size() > query.limit ||
            result.spells.size() > limits.maximumPageRows) {
        return rejected(QStringLiteral("Spell result count exceeds its bound."),
                        GameDataError::ResultTooLarge);
    }
    if (result.hasMore != !result.continuation.isEmpty()) {
        return rejected(QStringLiteral(
                "Spell continuation state is inconsistent."),
                        GameDataError::CorruptPack);
    }
    if (result.hasMore && result.spells.isEmpty()) {
        return rejected(QStringLiteral(
                "An empty spell page cannot advertise more records."),
                GameDataError::CorruptPack);
    }
    if (result.continuation.size() > limits.maximumContinuationBytes ||
            result.continuation.contains('\0')) {
        return rejected(QStringLiteral("Spell continuation token exceeds its bound."),
                        GameDataError::ResultTooLarge);
    }

    QString previous;
    for (const SpellRecord &spell : result.spells) {
        const GameDataValidationResult recordValidation =
                validateRecord(spell, limits);
        if (!recordValidation.valid)
            return recordValidation;
        if (!previous.isEmpty() && compareNames(previous, spell.name) >= 0) {
            return rejected(QStringLiteral(
                    "Spell results are not in unique deterministic name order."),
                    GameDataError::CorruptPack);
        }
        previous = spell.name;
    }
    if (result.retainedUtf8Bytes() > limits.maximumPageUtf8Bytes) {
        return rejected(QStringLiteral("Spell result bytes exceed their bound."),
                        GameDataError::ResultTooLarge);
    }
    return accepted();
}

GameDataValidationResult GameDataQueryPolicy::validate(
        const RecipePageQuery &query, const GameDataQueryLimits &limits) {
    if (limits.maximumFilterUtf8Bytes <= 0 ||
            limits.maximumContinuationBytes < 0 ||
            limits.maximumPageRows <= 0) {
        return rejected(QStringLiteral("Game-data query limits are invalid."));
    }
    if (!validText(query.nameContains, limits.maximumFilterUtf8Bytes, true) ||
            !validText(query.material, limits.maximumFilterUtf8Bytes, true)) {
        return rejected(QStringLiteral(
                "Recipe filters must be trimmed printable text within the filter bound."));
    }
    if (query.types.size() > 4) {
        return rejected(QStringLiteral(
                "Recipe type filters accept at most four disciplines."));
    }
    for (const QString &type : query.types) {
        if (!validText(type, limits.maximumFilterUtf8Bytes, false)) {
            return rejected(QStringLiteral(
                    "Recipe type filters must be trimmed printable text."));
        }
    }
    if (query.limit <= 0 || query.limit > limits.maximumPageRows) {
        return rejected(QStringLiteral("Recipe page size exceeds its bound."));
    }
    if (query.continuation.size() > limits.maximumContinuationBytes ||
            query.continuation.contains('\0')) {
        return rejected(QStringLiteral("Recipe continuation token is invalid."));
    }
    return accepted();
}

} // namespace GrayEngine
