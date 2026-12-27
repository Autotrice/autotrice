// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "commander_party.h"
#include "libcockatrice/rules/commander_party_json.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>

namespace rules::party
{

namespace
{

QString textOf(const QJsonObject &object, const char *key)
{
    return object.value(QLatin1String(key)).toString();
}

int intOf(const QJsonObject &object, const char *key, int fallback)
{
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isDouble() ? value.toInt() : fallback;
}

bool boolOf(const QJsonObject &object, const char *key, bool fallback)
{
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isBool() ? value.toBool() : fallback;
}

PartyCardDef cardFrom(const QJsonObject &object)
{
    PartyCardDef card;
    card.id = textOf(object, "id");
    card.name = textOf(object, "name");
    card.subtitle = textOf(object, "subtitle");
    card.text = textOf(object, "text");
    card.scriptKey = textOf(object, "scriptKey");
    card.script = textOf(object, "script");
    card.documented = boolOf(object, "documented", true);
    return card;
}

PartySpaceDef spaceFrom(const QJsonObject &object)
{
    PartySpaceDef space;
    space.id = textOf(object, "id");
    space.name = textOf(object, "name");
    space.text = textOf(object, "text");
    space.scriptKey = textOf(object, "scriptKey");
    space.script = textOf(object, "script");
    space.documented = boolOf(object, "documented", true);
    return space;
}

PartyCounterDef counterFrom(const QJsonObject &object)
{
    PartyCounterDef counter;
    counter.key = textOf(object, "key");
    counter.label = textOf(object, "label");
    counter.initial = intOf(object, "initial", 0);
    counter.min = intOf(object, "min", 0);
    counter.max = intOf(object, "max", 999);
    counter.perPlayer = boolOf(object, "perPlayer", false);
    counter.movesTo = textOf(object, "movesTo");
    return counter;
}

PartyStatusDef statusFrom(const QJsonObject &object)
{
    PartyStatusDef status;
    status.id = textOf(object, "id");
    status.label = textOf(object, "label");
    status.text = textOf(object, "text");
    return status;
}

PartyRulesetDef rulesetFrom(const QJsonObject &object)
{
    PartyRulesetDef ruleset;
    ruleset.id = textOf(object, "id");
    ruleset.name = textOf(object, "name");
    ruleset.setCode = textOf(object, "set");
    ruleset.summary = textOf(object, "summary");

    const QJsonObject board = object.value(QLatin1String("board")).toObject();
    ruleset.boardName = textOf(board, "name");
    ruleset.positionLabel = textOf(board, "positionLabel");
    ruleset.setup = textOf(board, "setup");
    ruleset.startIndex = intOf(board, "start", 0);
    ruleset.ring = boolOf(board, "ring", true);
    ruleset.positionPerPlayer = boolOf(board, "perPlayer", false);
    ruleset.positionEnabled = boolOf(board, "position", true);

    for (const QJsonValue &value : object.value(QLatin1String("spaces")).toArray()) {
        ruleset.spaces.append(spaceFrom(value.toObject()));
    }
    for (const QJsonValue &value : object.value(QLatin1String("cards")).toArray()) {
        ruleset.cards.append(cardFrom(value.toObject()));
    }
    for (const QJsonValue &value : object.value(QLatin1String("counters")).toArray()) {
        ruleset.counters.append(counterFrom(value.toObject()));
    }
    for (const QJsonValue &value : object.value(QLatin1String("statuses")).toArray()) {
        ruleset.statuses.append(statusFrom(value.toObject()));
    }
    return ruleset;
}

const QList<PartyRulesetDef> &catalog()
{
    static const QList<PartyRulesetDef> parsed = [] {
        QList<PartyRulesetDef> out;
        const QByteArray json = QByteArray::fromRawData(kCommanderPartyJson, int(sizeof(kCommanderPartyJson) - 1));
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(json, &error);
        if (error.error != QJsonParseError::NoError) {
            qWarning("Commander Party catalog is not valid JSON at offset %d: %s", int(error.offset),
                     qPrintable(error.errorString()));
            return out;
        }
        for (const QJsonValue &value : document.object().value(QLatin1String("rulesets")).toArray()) {
            out.append(rulesetFrom(value.toObject()));
        }
        return out;
    }();
    return parsed;
}

} // namespace

const QList<PartyRulesetDef> &rulesets()
{
    return catalog();
}

} // namespace rules::party
