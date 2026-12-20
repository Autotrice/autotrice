#include "server_pack_recipes.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

namespace
{
bool fail(QString *error, const QString &path, const QString &message)
{
    if (error) {
        *error = QStringLiteral("%1: %2").arg(path, message);
    }
    return false;
}

bool readCard(const QJsonObject &object, PackRecipeCard &card, QString *error, const QString &path)
{
    card.name = object.value(QStringLiteral("name")).toString();
    card.set = object.value(QStringLiteral("set")).toString();
    card.number = object.value(QStringLiteral("number")).toString();
    card.providerId = object.value(QStringLiteral("providerId")).toString();
    if (card.name.isEmpty() || card.set.isEmpty()) {
        return fail(error, path, QStringLiteral("a card has no name or set"));
    }
    return true;
}

bool readSheet(const QJsonValue &value,
               PackRecipeSheet &sheet,
               int cardCount,
               QString *error,
               const QString &path,
               const QString &sheetName)
{
    const QJsonObject object = value.toObject();
    sheet.foil = object.value(QStringLiteral("foil")).toBool();
    const QJsonArray cards = object.value(QStringLiteral("cards")).toArray();
    for (const QJsonValue &entry : cards) {
        const QJsonArray pair = entry.toArray();
        if (pair.size() != 2) {
            return fail(error, path, QStringLiteral("sheet %1 has a card that is not [index, weight]").arg(sheetName));
        }
        PackRecipeSheetCard card;
        card.cardIndex = pair.at(0).toInt(-1);
        card.weight = pair.at(1).toInteger(0);
        if (card.cardIndex < 0 || card.cardIndex >= cardCount || card.weight < 1) {
            return fail(error, path, QStringLiteral("sheet %1 has an out-of-range card or weight").arg(sheetName));
        }
        sheet.totalWeight += card.weight;
        sheet.cards.append(card);
    }
    if (sheet.cards.isEmpty()) {
        return fail(error, path, QStringLiteral("sheet %1 has no cards").arg(sheetName));
    }
    return true;
}

bool readBooster(const QJsonValue &value,
                 PackBoosterRecipe &booster,
                 int cardCount,
                 QString *error,
                 const QString &path,
                 const QString &boosterName)
{
    const QJsonObject object = value.toObject();
    const QJsonObject sheets = object.value(QStringLiteral("sheets")).toObject();
    for (auto it = sheets.constBegin(); it != sheets.constEnd(); ++it) {
        PackRecipeSheet sheet;
        if (!readSheet(it.value(), sheet, cardCount, error, path, it.key())) {
            return false;
        }
        booster.sheets.insert(it.key(), sheet);
    }
    if (booster.sheets.isEmpty()) {
        return fail(error, path, QStringLiteral("booster %1 has no sheets").arg(boosterName));
    }
    const QJsonArray variants = object.value(QStringLiteral("variants")).toArray();
    for (const QJsonValue &variantValue : variants) {
        const QJsonObject variantObject = variantValue.toObject();
        PackRecipeVariant variant;
        variant.weight = variantObject.value(QStringLiteral("weight")).toInt(0);
        if (variant.weight < 1) {
            return fail(error, path, QStringLiteral("booster %1 has a variant with no weight").arg(boosterName));
        }
        const QJsonObject picks = variantObject.value(QStringLiteral("picks")).toObject();
        for (auto it = picks.constBegin(); it != picks.constEnd(); ++it) {
            const int count = it.value().toInt(0);
            if (count < 1 || !booster.sheets.contains(it.key())) {
                return fail(error, path,
                            QStringLiteral("booster %1 takes %2 cards from unknown sheet %3")
                                .arg(boosterName)
                                .arg(count)
                                .arg(it.key()));
            }
            variant.picks.insert(it.key(), count);
        }
        if (variant.picks.isEmpty()) {
            return fail(error, path, QStringLiteral("booster %1 has an empty variant").arg(boosterName));
        }
        booster.totalWeight += variant.weight;
        booster.variants.append(variant);
    }
    if (booster.variants.isEmpty()) {
        return fail(error, path, QStringLiteral("booster %1 has no variants").arg(boosterName));
    }
    return true;
}
} // namespace

bool Server_PackRecipes::loadDirectory(const QString &directory, QString *error)
{
    const QDir dir(directory);
    if (!dir.exists()) {
        if (error) {
            *error = QStringLiteral("%1: no such directory").arg(directory);
        }
        return false;
    }
    const QStringList files = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    // Parse into a fresh object first: a bad file must leave the previously loaded sets untouched.
    Server_PackRecipes loaded;
    for (const QString &file : files) {
        if (!loaded.loadFile(dir.filePath(file), error)) {
            return false;
        }
    }
    for (auto it = loaded.sets.constBegin(); it != loaded.sets.constEnd(); ++it) {
        sets.insert(it.key(), it.value());
    }
    return true;
}

bool Server_PackRecipes::loadFile(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return fail(error, path, QStringLiteral("cannot open"));
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        return fail(error, path, QStringLiteral("invalid JSON: %1").arg(parseError.errorString()));
    }
    const QJsonObject object = document.object();
    PackSetRecipes set;
    set.code = object.value(QStringLiteral("code")).toString();
    set.name = object.value(QStringLiteral("name")).toString();
    set.releasedAt = QDate::fromString(object.value(QStringLiteral("releasedAt")).toString(), Qt::ISODate);
    if (set.code.isEmpty()) {
        return fail(error, path, QStringLiteral("no set code"));
    }
    const QJsonArray cards = object.value(QStringLiteral("cards")).toArray();
    for (const QJsonValue &cardValue : cards) {
        PackRecipeCard card;
        if (!readCard(cardValue.toObject(), card, error, path)) {
            return false;
        }
        set.cards.append(card);
    }
    if (set.cards.isEmpty()) {
        return fail(error, path, QStringLiteral("no cards"));
    }
    const QJsonObject boosters = object.value(QStringLiteral("boosters")).toObject();
    for (auto it = boosters.constBegin(); it != boosters.constEnd(); ++it) {
        PackBoosterRecipe booster;
        if (!readBooster(it.value(), booster, set.cards.size(), error, path, it.key())) {
            return false;
        }
        set.boosters.insert(it.key(), booster);
    }
    if (set.boosters.isEmpty()) {
        return fail(error, path, QStringLiteral("no boosters"));
    }
    sets.insert(set.code.toUpper(), set);
    return true;
}

bool Server_PackRecipes::hasSet(const QString &code) const
{
    return sets.contains(code.toUpper());
}

const PackSetRecipes *Server_PackRecipes::set(const QString &code) const
{
    const auto it = sets.constFind(code.toUpper());
    return it == sets.constEnd() ? nullptr : &it.value();
}

QStringList Server_PackRecipes::setCodes() const
{
    QStringList codes = sets.keys();
    codes.sort();
    return codes;
}

int Server_PackRecipes::setCount() const
{
    return sets.size();
}
