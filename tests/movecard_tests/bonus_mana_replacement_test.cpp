/** @file bonus_mana_replacement_test.cpp
 *  @brief #3619: a `ProduceMana` replacement changes the mana the tapped permanent makes, never the mana a separate
 *         triggered mana ability adds (CR 605.1b). A bonus "of any type that land produced" reads what the land made
 *         after the replacement. Each case runs with made-up cards and, with FORGE_CARDSFOLDER set, the real scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <tuple>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kReflected = "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | "
                         "Defined$ You\n";

/// One card of the matrix: a made-up script, and the real card (name and path under cardsfolder) it stands for.
struct MatrixCard
{
    const char *fixture;
    QString text;
    const char *real;
    const char *path;
};

QString replacer(const char *name, const char *filter, const char *body)
{
    return QStringLiteral("Name:%1\nTypes:Enchantment\nR:Event$ ProduceMana | ActiveZones$ Battlefield | %2 | "
                          "ReplaceWith$ Body\nSVar:Body:DB$ ReplaceMana | %3\n")
        .arg(QLatin1String(name), QLatin1String(filter), QLatin1String(body));
}

QString aura(const char *name, const char *body)
{
    return QStringLiteral("Name:%1\nTypes:Enchantment Aura\nT:Mode$ TapsForMana | ValidCard$ Card.AttachedBy | "
                          "Execute$ TrigMana | Static$ True\nSVar:TrigMana:DB$ Mana | %2 | "
                          "Defined$ TriggeredCardController\n")
        .arg(QLatin1String(name), QLatin1String(body));
}

const QList<MatrixCard> &replacers()
{
    static const QList<MatrixCard> cards = {
        {"Test Twice", replacer("Test Twice", "ValidActivator$ You | ValidCard$ Permanent", "ReplaceAmount$ 2"),
         "Mana Reflection", "m/mana_reflection.txt"},
        {"Test Thrice", replacer("Test Thrice", "ValidActivator$ You | ValidCard$ Permanent", "ReplaceAmount$ 3"),
         "Nyxbloom Ancient", "n/nyxbloom_ancient.txt"},
        {"Test Basic Thrice",
         replacer("Test Basic Thrice", "ValidActivator$ You | ValidCard$ Land.Basic", "ReplaceAmount$ 3"),
         "Virtue of Strength", "v/virtue_of_strength_garenbrig_growth.txt"},
        {"Test Swampland", replacer("Test Swampland", "ValidCard$ Land", "ReplaceMana$ B"), "Contamination",
         "c/contamination.txt"},
        {"Test Dark", replacer("Test Dark", "ValidCard$ Land", "ReplaceType$ B"), "Infernal Darkness",
         "i/infernal_darkness.txt"},
    };
    return cards;
}

const QList<MatrixCard> &bonuses()
{
    static const QString wake = QStringLiteral("Types:Enchantment\nT:Mode$ TapsForMana | ValidCard$ Land | "
                                               "Activator$ You | Execute$ TrigMana | TriggerZones$ Battlefield | "
                                               "Static$ True\n") +
                                QLatin1String(kReflected);
    static const QList<MatrixCard> cards = {
        {"Test Wake", QStringLiteral("Name:Test Wake\n") + wake, "Mirari's Wake", "m/miraris_wake.txt"},
        {"Test Surge", QStringLiteral("Name:Test Surge\n") + wake, "Zendikar Resurgent", "z/zendikar_resurgent.txt"},
        {"Test Growth", aura("Test Growth", "Produced$ G"), "Wild Growth", "w/wild_growth.txt"},
        {"Test Sprawl", aura("Test Sprawl", "Produced$ Chosen"), "Utopia Sprawl", "u/utopia_sprawl.txt"},
        {"Test Fertile", aura("Test Fertile", "Produced$ Any"), "Fertile Ground", "f/fertile_ground.txt"},
    };
    return cards;
}

const QList<MatrixCard> &lands()
{
    static const QList<MatrixCard> cards = {
        {"Forest", QStringLiteral("Name:Forest\nTypes:Basic Land Forest\n"), "Forest", nullptr},
        {"Test Dual", QStringLiteral("Name:Test Dual\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo R G\n"),
         "Stomping Ground", "s/stomping_ground.txt"},
        {"Test Turf", QStringLiteral("Name:Test Turf\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ R G\n"),
         "Gruul Turf", "g/gruul_turf.txt"},
    };
    return cards;
}

const char *kScripts[][2] = {
    // Pulse of Llanowar: the activator picks the land's colour.
    {"pulse", "Name:Test Pulse\nTypes:Enchantment\n"
              "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land.Basic+YouCtrl | ReplaceWith$ Any\n"
              "SVar:Any:DB$ ReplaceMana | ReplaceType$ Any\n"},
    // Damping Sphere's mana line.
    {"sphere", "Name:Test Sphere\nTypes:Artifact\n"
               "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ManaAmount$ GE2 | "
               "ReplaceWith$ ProduceC\nSVar:ProduceC:DB$ ReplaceMana | ReplaceMana$ C\n"},
    // False Dawn's line, on a permanent: it names spells and abilities you control, not a tapped permanent.
    {"dawn", "Name:Test Dawn\nTypes:Enchantment\n"
             "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidSA$ SpellAbility.YouCtrl | ReplaceWith$ W\n"
             "SVar:W:DB$ ReplaceMana | ReplaceColor$ White\n"},
    // Gauntlet of Power: only for mana of the chosen colour.
    {"gauntlet", "Name:Test Gauntlet\nTypes:Artifact\n"
                 "T:Mode$ TapsForMana | ValidCard$ Land.Basic | Produced$ ChosenColor | Execute$ TrigMana | "
                 "TriggerZones$ Battlefield | Static$ True\n"
                 "SVar:TrigMana:DB$ Mana | Produced$ Chosen | Amount$ 1 | Defined$ TriggeredCardController\n"},
    // Vernal Bloom: everyone's Forests.
    {"bloom", "Name:Test Bloom\nTypes:Enchantment\n"
              "T:Mode$ TapsForMana | ValidCard$ Forest | Execute$ TrigMana | TriggerZones$ Battlefield | Static$ True\n"
              "SVar:TrigMana:DB$ Mana | Produced$ G | Defined$ TriggeredCardController\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const QList<MatrixCard> *list : {&replacers(), &bonuses(), &lands()}) {
        for (const MatrixCard &card : *list) {
            deck.addCard(card.fixture, "main");
            if (qstrcmp(card.fixture, card.real) != 0) {
                deck.addCard(card.real, "main");
            }
        }
    }
    for (const char *name : {"Test Pulse", "Test Sphere", "Test Dawn", "Test Gauntlet", "Test Gauntlet", "Test Bloom"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QString cardsFolder()
{
    return QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
}

/// The pool of a player as letters in WUBRGC order.
QString sorted(const QString &letters)
{
    QString out;
    for (const QChar c : QStringLiteral("WUBRGC")) {
        out += QString(int(letters.count(c)), c);
    }
    return out;
}

class BonusManaTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const QList<MatrixCard> *list : {&replacers(), &bonuses(), &lands()}) {
            for (const MatrixCard &card : *list) {
                server.library.addScript(QString::fromLatin1(card.fixture), card.text);
            }
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QString pool(Server_Player *player)
    {
        QString letters;
        const QList<QPair<QString, QChar>> names = {{"w", 'W'}, {"u", 'U'}, {"b", 'B'}, {"r", 'R'}, {"g", 'G'}, {"x", 'C'}};
        for (const auto &[name, letter] : names) {
            for (const Server_Counter *c : player->getCounters()) {
                if (c->getName() == name) {
                    letters += QString(qMax(0, c->getCount()), letter);
                }
            }
        }
        return letters;
    }

    struct Tapped
    {
        Response::ResponseCode code = Response::RespInternalError;
        bool asks = false;
        QStringList options;
    };

    static Tapped tapOnce(Server_Player *player, const Server_Card *card, const QStringList &choice)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        Tapped out;
        out.code = player->cmdTapForMana(cmd, rc, ges);
        if (const auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            out.asks = re->needs_choice();
            for (const std::string &option : re->options()) {
                out.options << QString::fromStdString(option);
            }
        }
        return out;
    }

    /// Taps @p card, answering each question with the next of @p answers (as `bonus:X` when it is asked that way).
    /// Returns what the pool gained, or why it did not work.
    static std::string tap(Server_Player *player, const Server_Card *card, const QStringList &answers = {})
    {
        return tapWith(player, card, answers).toStdString();
    }

    static QString tapWith(Server_Player *player, const Server_Card *card, QStringList answers)
    {
        const QString before = pool(player);
        QStringList choice;
        for (int step = 0; step < 6; ++step) {
            const Tapped tapped = tapOnce(player, card, choice);
            if (tapped.code != Response::RespOk) {
                return QStringLiteral("refused");
            }
            if (!tapped.asks) {
                if (!answers.isEmpty()) {
                    return QStringLiteral("did not ask for %1").arg(answers.join(QLatin1Char(',')));
                }
                QString gained = pool(player);
                for (const QChar c : before) {
                    gained.remove(gained.indexOf(c), 1);
                }
                return gained;
            }
            if (answers.isEmpty()) {
                return QStringLiteral("asks %1").arg(tapped.options.join(QLatin1Char(',')));
            }
            const QString answer = answers.takeFirst();
            const QString prefixed = QStringLiteral("bonus:") + answer;
            if (!tapped.options.contains(answer) && !tapped.options.contains(prefixed)) {
                return QStringLiteral("%1 is not in %2").arg(answer, tapped.options.join(QLatin1Char(',')));
            }
            choice << (tapped.options.contains(answer) ? answer : prefixed);
        }
        return QStringLiteral("asks without end");
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// Undoes the last tap; the pool and the land have to be as before it.
    static void undoTap(Server_Player *player, const Server_Card *land)
    {
        ASSERT_EQ(undoMana(player), Response::RespOk);
        EXPECT_EQ(pool(player), QString());
        EXPECT_FALSE(land->getTapped());
    }
};

/// (real cards, replacer, bonus)
class BonusManaMatrixTest : public BonusManaTest, public ::testing::WithParamInterface<std::tuple<bool, int, int>>
{
protected:
    /// The name to use for @p card, its real script loaded when the case runs with real cards.
    QString use(const MatrixCard &card, bool real)
    {
        if (!real || !card.path) {
            return QString::fromLatin1(card.fixture);
        }
        QFile file(cardsFolder() + QLatin1Char('/') + QLatin1String(card.path));
        if (!file.open(QIODevice::ReadOnly)) {
            ADD_FAILURE() << "can't read " << card.path;
            return {};
        }
        server.library.addScript(QString::fromLatin1(card.real), QString::fromUtf8(file.readAll()));
        return QString::fromLatin1(card.real);
    }
};

TEST_P(BonusManaMatrixTest, OnlyTheLandsOwnManaIsReplaced)
{
    const auto [real, replacerIndex, bonusIndex] = GetParam();
    if (real && cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const MatrixCard &replacerCard = replacers().at(replacerIndex);
    const QString replacerName = use(replacerCard, real);
    const QString bonusName = use(bonuses().at(bonusIndex), real);
    QStringList landNames;
    for (const MatrixCard &land : lands()) {
        landNames << use(land, real);
    }
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, replacerName), nullptr);

    // What each land makes under the replacement alone.
    QList<Server_Card *> cards;
    QStringList own;
    QList<QStringList> landAnswers;
    for (const QString &name : landNames) {
        Server_Card *land = put(p, name);
        ASSERT_NE(land, nullptr);
        cards << land;
        landAnswers << (tapOnce(p, land, {}).asks ? QStringList{"R"} : QStringList{});
        if (land->getTapped()) {
            undoTap(p, land);
        }
        own << tapWith(p, land, landAnswers.last());
        undoTap(p, land);
    }
    const int times = replacerIndex == 0 ? 2 : 3;
    if (replacerIndex < 3) {
        EXPECT_EQ(own[0], QString(times, 'G'));
        EXPECT_EQ(own[2].size(), replacerIndex == 2 ? 2 : 2 * times); // Virtue of Strength: basic lands only
    } else {
        EXPECT_EQ(own[0], QStringLiteral("B"));
        EXPECT_FALSE(own[2].contains('R') || own[2].contains('G')) << own[2].toStdString();
    }

    Server_Card *bonus = put(p, bonusName);
    ASSERT_NE(bonus, nullptr);
    bonus->setChosenColor(QStringLiteral("White")); // read by Utopia Sprawl only
    for (int i = 0; i < cards.size(); ++i) {
        SCOPED_TRACE(landNames[i].toStdString() + " making " + own[i].toStdString());
        QStringList answers = landAnswers[i];
        QString added;
        if (bonusIndex < 2) {
            // One mana of a type the land made after the replacement; two types ask.
            const bool twoTypes = own[i].contains('R') && own[i].contains('G');
            added = twoTypes ? QStringLiteral("G") : own[i].left(1);
            if (twoTypes) {
                answers << added;
            }
        } else {
            bonus->setParentCard(cards[i]);
            added = bonusIndex == 2 ? QStringLiteral("G") : bonusIndex == 3 ? QStringLiteral("W") : QStringLiteral("U");
            if (bonusIndex == 4) {
                answers << added;
            }
        }
        EXPECT_EQ(tap(p, cards[i], answers), sorted(own[i] + added).toStdString());
        undoTap(p, cards[i]);
    }
    bonus->setParentCard(nullptr);
}

INSTANTIATE_TEST_SUITE_P(Cards,
                         BonusManaMatrixTest,
                         ::testing::Combine(::testing::Bool(), ::testing::Range(0, 5), ::testing::Range(0, 5)));

TEST_F(BonusManaTest, AReflectedBonusFollowsAReplacementByAmount)
{
    startGame();
    put(players[1], "Test Sphere");
    put(players[0], "Test Wake");
    Server_Card *turf = put(players[0], "Test Turf");
    const std::string gained = tap(players[0], turf);
    EXPECT_EQ(gained, std::string(gained.size(), 'C')) << "the land made only {C}, so there is no type to ask for";
    EXPECT_GE(gained.size(), 2);
}

// "mana of a color of your choice": the land's colour is settled first, then the bonus that reads it.
TEST_F(BonusManaTest, AReflectedBonusFollowsTheChosenColour)
{
    startGame();
    put(players[0], "Test Pulse");
    put(players[0], "Test Wake");
    Server_Card *forest = put(players[0], "Forest");
    EXPECT_EQ(tap(players[0], forest, {"U"}), "UU");
    undoTap(players[0], forest);
}

TEST_F(BonusManaTest, AChosenLandColourLeavesOtherBonusesAlone)
{
    startGame();
    put(players[0], "Test Pulse");
    Server_Card *growth = put(players[0], "Test Growth");
    Server_Card *fertile = put(players[0], "Test Fertile");
    Server_Card *forest = put(players[0], "Forest");
    growth->setParentCard(forest);
    EXPECT_EQ(tap(players[0], forest, {"U"}), "UG");
    undoTap(players[0], forest);
    fertile->setParentCard(forest);
    EXPECT_EQ(tap(players[0], forest, {"U", "R"}), "URG");
    undoTap(players[0], forest);
    growth->setParentCard(nullptr);
    fertile->setParentCard(nullptr);
}

// CR 106.12a: "tapped for mana of the chosen color" looks at the mana the land really made.
TEST_F(BonusManaTest, ABonusForOneColourReadsTheReplacedMana)
{
    startGame();
    put(players[1], "Test Dark");
    Server_Card *green = put(players[0], "Test Gauntlet");
    green->setChosenColor(QStringLiteral("Green"));
    Server_Card *forest = put(players[0], "Forest");
    EXPECT_EQ(tap(players[0], forest), "B");
    undoTap(players[0], forest);
    green->setChosenColor(QStringLiteral("Black"));
    EXPECT_EQ(tap(players[0], forest), "BB");
}

// False Dawn names the spells and abilities you control, so a triggered mana ability of yours is covered too.
TEST_F(BonusManaTest, ALineAboutYourAbilitiesCoversYourTriggers)
{
    startGame();
    put(players[0], "Test Dawn");
    Server_Card *growth = put(players[0], "Test Growth");
    Server_Card *forest = put(players[0], "Forest");
    growth->setParentCard(forest);
    EXPECT_EQ(tap(players[0], forest), "WW");
    undoTap(players[0], forest);
    growth->setParentCard(nullptr);
    put(players[1], "Test Bloom"); // their ability, not yours
    EXPECT_EQ(tap(players[0], forest), "WG");
    undoTap(players[0], forest);
    // Their Forest: the land's ability is theirs, and so is the Bloom's.
    Server_Card *theirs = put(players[1], "Forest");
    EXPECT_EQ(tap(players[1], theirs), "GG");
}

} // namespace
