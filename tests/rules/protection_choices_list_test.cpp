// PROTECTION-CHOICES: `Protection | Gains$ Choice | Choices$ <list>` with colorless, a card type or CardType beside
// the colours. Script lines are made up in Forge syntax; the sample-card check reads real scripts when
// FORGE_CARDSFOLDER is set.

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/script_support.h>

namespace rules
{
struct ProtectionChoice
{
    QString key;
    QString label;
    QString keyword;
};
bool parseProtectionChoices(const QString &list, QList<ProtectionChoice> &out);
} // namespace rules

using namespace rules;

namespace
{
QStringList keysOf(const QString &list, bool *ok = nullptr)
{
    QList<ProtectionChoice> options;
    const bool parsed = parseProtectionChoices(list, options);
    if (ok) {
        *ok = parsed;
    }
    QStringList keys;
    for (const ProtectionChoice &option : options) {
        keys.append(option.key);
    }
    return keys;
}

bool supported(const QString &line)
{
    const CardScript card = CardScript::parse(QStringLiteral("Name:Test\nTypes:Sorcery\nA:%1\n").arg(line));
    return checkSupport(card.faces[0]).abilities.value(0).supported;
}
} // namespace

TEST(ProtectionChoices, AnyColorIsTheFiveColoursAsBefore)
{
    EXPECT_EQ(keysOf("AnyColor"), (QStringList{"white", "blue", "black", "red", "green"}));
    QList<ProtectionChoice> options;
    ASSERT_TRUE(parseProtectionChoices("AnyColor", options));
    EXPECT_EQ(options.first().keyword, "Protection:Card.White");
    EXPECT_EQ(options.first().label, "White");
}

TEST(ProtectionChoices, ListsAreReadInAnyOrderAndCase)
{
    EXPECT_EQ(keysOf("AnyColor,colorless").last(), "colorless");
    EXPECT_EQ(keysOf("colorless,AnyColor").first(), "colorless");
    EXPECT_EQ(keysOf("anycolor, Artifact").last(), "Artifact");
    EXPECT_EQ(keysOf("artifact"), QStringList{"Artifact"});
    EXPECT_EQ(keysOf("CardType").size(), 9);
    EXPECT_EQ(keysOf("Artifact,CardType").size(), 9); // no duplicate
    QList<ProtectionChoice> options;
    ASSERT_TRUE(parseProtectionChoices("colorless,Instant", options));
    EXPECT_EQ(options[0].keyword, "Protection:Card.Colorless");
    EXPECT_EQ(options[1].keyword, "Protection:Instant");
}

TEST(ProtectionChoices, UnknownWordsAreRefused)
{
    for (const char *list : {"", "Colorless2", "AnyColor,Vampire", "AnyColor,", "Permanent", "Card",
                             "AnyColor,Multicolor", "ChosenType", "Player"}) {
        bool ok = true;
        const QStringList keys = keysOf(QString::fromLatin1(list), &ok);
        EXPECT_FALSE(ok) << list;
        EXPECT_TRUE(keys.isEmpty()) << list;
    }
}

TEST(ProtectionChoices, KeywordsParseAndMatch)
{
    QList<ProtectionChoice> options;
    ASSERT_TRUE(parseProtectionChoices("AnyColor,colorless,CardType", options));
    CardFacts artifact;
    artifact.typesKnown = true;
    artifact.types = {"Artifact", "Creature"};
    artifact.colorsKnown = true;
    CardFacts redInstant;
    redInstant.typesKnown = true;
    redInstant.types = {"Instant"};
    redInstant.colorsKnown = true;
    redInstant.colors = {"Red"};
    CardFacts unknown;
    for (const ProtectionChoice &option : options) {
        const ProtectionSpec spec = ProtectionSpec::parse(option.keyword);
        ASSERT_TRUE(spec.present) << option.keyword.toStdString();
        EXPECT_EQ(spec.matches(unknown), Match::Unknown) << option.keyword.toStdString();
        const bool isArtifact = option.key == "Artifact";
        const bool isColorless = option.key == "colorless";
        const bool isCreature = option.key == "Creature";
        EXPECT_EQ(spec.matches(artifact), (isArtifact || isColorless || isCreature) ? Match::Yes : Match::No)
            << option.keyword.toStdString();
        EXPECT_EQ(spec.matches(redInstant), (option.key == "red" || option.key == "Instant") ? Match::Yes : Match::No)
            << option.keyword.toStdString();
    }
}

TEST(ProtectionChoices, SupportCheckAndHandlerAgree)
{
    EXPECT_TRUE(supported("SP$ Protection | Gains$ Choice | Choices$ AnyColor"));
    EXPECT_TRUE(supported("SP$ Protection | Gains$ Choice | Choices$ AnyColor,colorless"));
    EXPECT_TRUE(supported("SP$ Protection | Gains$ Choice | Choices$ AnyColor,Artifact"));
    EXPECT_TRUE(supported("SP$ Protection | Gains$ Choice | Choices$ CardType"));
    EXPECT_FALSE(supported("SP$ Protection | Gains$ Choice | Choices$ AnyColor,Vampire"));
    EXPECT_FALSE(supported("SP$ Protection | Gains$ Choice"));
}

TEST(ProtectionChoices, SampleCards)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const char *files[] = {"g/giver_of_runes.txt", "a/angelic_intervention.txt", "a/apostles_blessing.txt",
                           "j/jeweled_spirit.txt", "r/razor_barrier.txt",        "p/pippin_guard_of_the_citadel.txt"};
    for (const char *rel : files) {
        QFile file(folder + QStringLiteral("/") + QString::fromLatin1(rel));
        if (!file.exists()) {
            file.setFileName(folder + QStringLiteral("/forge-gui/res/cardsfolder/") + QString::fromLatin1(rel));
        }
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
        const CardScript card = CardScript::parse(QString::fromUtf8(file.readAll()));
        const FaceSupport support = checkSupport(card.faces[0]);
        for (const AbilitySupport &ability : support.abilities) {
            if (ability.api == QLatin1String("Protection")) {
                EXPECT_TRUE(ability.supported) << rel << ": " << ability.reasons.join(',').toStdString();
            }
        }
        std::string reasons;
        for (const AbilitySupport &ability : support.abilities) {
            reasons += ability.api.toStdString() +
                       (ability.supported ? "=ok " : "=NO(" + ability.reasons.join(',').toStdString() + ") ");
        }
        std::cout << rel << ": " << reasons << " veto=" << support.vetoReasons.join(',').toStdString() << "\n";
    }
}
