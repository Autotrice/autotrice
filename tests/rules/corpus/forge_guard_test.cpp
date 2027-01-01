// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Guards over every card script in FORGE_CARDSFOLDER (#4656): each parses, the parser names what it synthesizes
// `__kw_`, and each API a script uses is owned by the EffectRegistry or listed here as not being so.
#include "libcockatrice/rules/card_script_library.h"
#include "libcockatrice/rules/effect_registry.h"
#include "libcockatrice/rules/rules_primitives.h"

#include <QFile>
#include <QRegularExpression>
#include <gtest/gtest.h>

using namespace rules;

namespace
{

/// Keys CardScript::parse doesn't read. It keeps them in unknownKeys.
const QSet<QString> kUnreadKeys = {"Lights", "MeldPair", "SETCOLORID"};

/// APIs no one automates. An ability that uses one is refused with `api:<name>`.
const QSet<QString> kUnsupportedApis = {
    "Abandon",
    "AdvanceCrank",
    "AssembleContraption",
    "Camouflage",
    "ChooseSector",
    "ClaimThePrize",
    "ExchangeZone",
    "ExchangeControlVariant",
    "GainOwnership",
    "FlipOntoBattlefield",
    "Heist",
    "Intensify",
    "LosePerpetual",
    "MultiplePiles",
    "OpenAttraction",
    "RemoveFromGame",
    "RemoveFromMatch",
    "RunChaos",
    "SetInMotion",
    "Subgame",
};

/// APIs that appear only as the bodies of a replacement effect's `ReplaceWith$`. They aren't effects, so they
/// have no registry entry: replacement_spec.cpp reads them (HealDamage and Regeneration as `DB` bodies).
const QSet<QString> kReplacementBodyApis = {"HealDamage",   "Regeneration",       "ReplaceCounter", "ReplaceDamage",
                                            "ReplaceEffect", "ReplaceMana",       "ReplaceSplitDamage",
                                            "ReplaceToken"};

class ForgeGuard : public ::testing::Test
{
protected:
    void SetUp() override
    {
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        if (folder.isEmpty()) {
            GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder to run the Forge-wide guards";
        }
        ASSERT_GT(library.index(folder), 0);
    }

    CardScriptLibrary library;
};

/// The SVar names the script text defines, per face, split where CardScript::parse splits them.
QList<QSet<QString>> definedSVars(const QString &path)
{
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << path.toStdString();
    QList<QSet<QString>> faces{{}};
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    for (QString line : lines) {
        line = line.trimmed();
        if (line == QLatin1String("ALTERNATE") || line.startsWith(QLatin1String("SPECIALIZE:"))) {
            faces.append(QSet<QString>{});
        } else if (line.startsWith(QLatin1String("SVar:"))) {
            faces.last().insert(line.section(QLatin1Char(':'), 1, 1));
        }
    }
    return faces;
}

/// A name the parser may define without the prefix, because the script itself reads it and never defines it:
/// an announced count, or a die-roll result (whose ':' no card SVar name can hold).
bool readByTheScript(const QString &name, const QString &value)
{
    return name.startsWith(QLatin1String("RollResult:")) ||
           ((name == QLatin1String("NumTimes") || name == QLatin1String("X")) && value == QLatin1String("Count$xPaid"));
}

} // namespace

TEST_F(ForgeGuard, EveryScriptParsesAndSynthesizedSVarsArePrefixed)
{
    for (const QString &path : library.paths()) {
        const auto script = library.load(path);
        ASSERT_TRUE(script) << path.toStdString();
        const QList<QSet<QString>> defined = definedSVars(path);
        ASSERT_EQ(script->faces.size(), defined.size()) << path.toStdString();
        for (int i = 0; i < script->faces.size(); ++i) {
            const CardFace &face = script->faces[i];
            EXPECT_FALSE(face.name.isEmpty() && face.copyFaceFrom.isEmpty()) << path.toStdString();
            for (const QString &key : face.unknownKeys) {
                EXPECT_TRUE(kUnreadKeys.contains(key)) << path.toStdString() << ": " << key.toStdString();
            }
            for (const QString &name : defined[i]) {
                EXPECT_FALSE(isKeywordSVar(name))
                    << path.toStdString() << " defines the reserved name " << name.toStdString();
            }
            for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
                EXPECT_TRUE(defined[i].contains(it.key()) || isKeywordSVar(it.key()) ||
                            readByTheScript(it.key(), it.value()))
                    << path.toStdString() << ": synthesized SVar " << it.key().toStdString();
            }
        }
    }
}

TEST_F(ForgeGuard, EveryApiIsOwnedOrListed)
{
    // A second built-in entry for an API is fatal when the registry is built, so an entry is the one owner.
    const EffectRegistry &registry = EffectRegistry::instance();
    QSet<QString> unowned;
    for (const QString &path : library.paths()) {
        const auto script = library.load(path);
        ASSERT_TRUE(script) << path.toStdString();
        for (const CardFace &face : script->faces) {
            QList<ScriptAbility> lines = face.abilities;
            for (const QString &value : face.svars) {
                lines.append(ScriptAbility::parse(value));
            }
            for (const ScriptAbility &line : std::as_const(lines)) {
                // An `ST$` line, and an SVar that isn't an ability, name no API.
                if (line.api.isEmpty() || (line.kind != QLatin1String("AB") && line.kind != QLatin1String("DB") &&
                                           line.kind != QLatin1String("SP"))) {
                    continue;
                }
                if (!registry.entry(line.api)) {
                    unowned.insert(line.api);
                }
            }
        }
    }
    const QSet<QString> listed = kUnsupportedApis + kReplacementBodyApis;
    for (const QString &api : unowned - listed) {
        ADD_FAILURE() << api.toStdString() << " has no EffectRegistry entry and isn't listed";
    }
    for (const QString &api : listed - unowned) {
        ADD_FAILURE() << api.toStdString() << " is listed, but is owned or no script uses it";
    }
}
