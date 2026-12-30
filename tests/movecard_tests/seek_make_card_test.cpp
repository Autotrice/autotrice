/** @file seek_make_card_test.cpp
 *  @brief Tests for Seek (random matching cards from the library to the hand) and MakeCard (conjure a named card into
 *         the hand, graveyard or exile): the support checks, the picks, the notices, refusals and undo. Made-up cards
 *         drive the mechanics; real Forge links (FORGE_CARDSFOLDER, skipped when unset) are checked and one is
 * resolved.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// The global `RNG_Abstract *rng` is defined by the movecard test group, not in this file.
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"seekland", "Name:Test Seek Land\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Type$ Land\n"},
    {"seektop", "Name:Test Seek Top\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ Seek | DefinedCards$ Top_2_OfLibrary | Type$ Land\n"},
    {"seekbears", "Name:Test Seek Bears\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Num$ 2 | Type$ Creature.Bear\n"},
    {"seeknone", "Name:Test Seek None\nManaCost:G\nTypes:Sorcery\nA:SP$ Seek | Type$ Planeswalker\n"},
    {"mkhand", "Name:Test Make Hand\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ Test Cheap | "
               "Zone$ Hand | Amount$ 2\n"},
    {"mkgrave", "Name:Test Make Grave\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ Test Cheap | "
                "Zone$ Graveyard\n"},
    {"mkfield", "Name:Test Make Field\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ Test Cheap | "
                "Zone$ Battlefield | Amount$ 2\n"},
    {"mkart",
     "Name:Test Make Artifact\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ Test Trinket | "
     "Zone$ Battlefield\n"},
    {"mkland", "Name:Test Make Land\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ Test Forest | "
               "Zone$ Battlefield\n"},
    {"trinket", "Name:Test Trinket\nManaCost:1\nTypes:Artifact\n"},
    {"mkmissing", "Name:Test Make Missing\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Conjure$ True | Name$ No Such "
                  "Card | Zone$ Hand\n"},
    // The link of Preponderant Pearl's conjure trigger, as written in its script, run as a spell.
    {"mkponder",
     "Name:Test Make Ponder\nManaCost:G\nTypes:Sorcery\nA:SP$ MakeCard | Name$ Ponder | Zone$ Hand | Conjure$ True\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"cheap", "Name:Test Cheap\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"big", "Name:Test Big\nManaCost:4 G G\nTypes:Creature Wurm\nPT:6/6\n"},
};

const char *kRealFiles[][2] = {
    {"s/skyshroud_lookout.txt", "lookout"},
    {"p/preponderant_pearl.txt", "pearl"},
    {"s/suntail_squadron.txt", "squadron"},
    {"p/ponder.txt", "ponder"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Seek Land", "Test Seek Top", "Test Seek Bears", "Test Seek None", "Test Make Hand", "Test Make Grave",
          "Test Make Field", "Test Make Artifact", "Test Make Land", "Test Make Missing", "Test Make Ponder"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Big", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Cheap", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SeekMakeCardTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool automate = true;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &real : kRealFiles) {
            const QString text = realScript(real[0]);
            if (!text.isEmpty()) {
                server.library.addScript(real[1], text);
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
                          .automateCardEffects = automate};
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts a card called names[i] at library index i, for each i in turn (the cards above stay untouched).
    static void arrange(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int i = 0; i < names.size(); ++i) {
            const QList<Server_Card *> cards = deck->getCards();
            int from = -1;
            for (int j = i; j < cards.size(); ++j) {
                if (cards[j]->getName() == names[i]) {
                    from = j;
                    break;
                }
            }
            ASSERT_GE(from, 0) << names[i].toStdString();
            if (from == i) {
                continue;
            }
            CardToMove move;
            move.set_card_id(from);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, i, 0), Response::RespOk);
        }
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

} // namespace

TEST_F(SeekMakeCardTest, SupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Seek | Type$ Card.nonLand")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Seek | Num$ 2 | Type$ Land | RememberFound$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Seek | Type$ Dragon")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Seek | Types$ Card.Land,Card.nonLand")), QStringList{});
    // The top cards of the library are read since #3094; another set is not.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Seek | DefinedCards$ Top_10_OfLibrary | Type$ Creature")),
              QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ Seek | DefinedCards$ Remembered | Type$ Creature")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Seek | Num$ Y | Type$ Land")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ MakeCard | Conjure$ True | Name$ Naturalize | Zone$ Hand")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ MakeCard | Conjure$ True | Name$ Siege Rhino | Amount$ 2 | Zone$ Graveyard")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ MakeCard | Conjure$ True | Name$ ChosenName | Zone$ Hand"))
                     .isEmpty());
    // A lone link has no chain to judge the ChooseCard producer; checkChain refuses it without a one-pick producer.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ MakeCard | Conjure$ True | DefinedName$ ChosenCard | Zone$ Hand"))
            .isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ MakeCard | Conjure$ True | Name$ Storm Crow | Zone$ Battlefield"))
            .isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ MakeCard | Conjure$ True | Name$ Storm Crow | Zone$ Library"))
            .isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Seek")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("MakeCard")), nullptr);
}

TEST_F(SeekMakeCardTest, SeekTakesAMatchingCardAndUndoRestoresTheLibrary)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek Land");
    arrange(p, {"Test Cheap", "Test Big", "Test Forest"});
    const QList<int> before = library(p);
    const int handBefore = int(p->getZones().value(ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    EXPECT_EQ(int(hand->getCards().size()), handBefore + 1);
    EXPECT_NE(hand->getCard(before[2]), nullptr); // the only land of the matching cards that LowestRng reaches first
    QList<int> expected = before;
    expected.removeAt(2);
    EXPECT_EQ(library(p), expected);
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(library(p), before);
    EXPECT_EQ(hand->getCard(before[2]), nullptr);
}

// "Seek a land card from among the top two cards of your library": one further down is never found.
TEST_F(SeekMakeCardTest, SeekFromTheTopCardsLooksNoFurther)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek Top");
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    arrange(p, {"Test Cheap", "Test Big", "Test Forest"});
    const QList<int> deep = library(p);
    GameEventStorage none;
    ASSERT_EQ(resolve(p, spell, none), Response::RespOk);
    EXPECT_EQ(library(p), deep) << "the only land near the top is the third card";
    ASSERT_EQ(undoResolve(p), Response::RespOk);

    arrange(p, {"Test Cheap", "Test Forest", "Test Big"});
    const QList<int> before = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_NE(hand->getCard(before[1]), nullptr);
    QList<int> expected = before;
    expected.removeAt(1);
    EXPECT_EQ(library(p), expected);
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(library(p), before);
}

TEST_F(SeekMakeCardTest, SeekTwoTakesTwoDistinctCardsInOrder)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek Bears");
    arrange(p, {"Test Big", "Test Cheap", "Test Forest", "Test Cheap"});
    const QList<int> before = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    EXPECT_NE(hand->getCard(before[1]), nullptr);
    EXPECT_NE(hand->getCard(before[3]), nullptr);
    EXPECT_EQ(library(p), QList<int>({before[0], before[2]}) + before.mid(4));
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(library(p), before);
}

TEST_F(SeekMakeCardTest, SeekWithNoMatchTakesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek None");
    const QList<int> before = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(library(p), before);
}

TEST_F(SeekMakeCardTest, SeekPicksWithTheRng)
{
    class HighestRng : public RNG_Abstract
    {
    public:
        unsigned int rand(int, int max) override
        {
            return static_cast<unsigned int>(max);
        }
    } highest;
    startGame();
    rng = &highest;
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek Land");
    const QList<int> before = library(p);
    Server_CardZone *deck = p->getZones().value(ZoneNames::DECK);
    int lastForest = -1;
    for (int i = 0; i < deck->getCards().size(); ++i) {
        if (deck->getCards()[i]->getName() == "Test Forest") {
            lastForest = i;
        }
    }
    ASSERT_GE(lastForest, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_NE(p->getZones().value(ZoneNames::HAND)->getCard(before[lastForest]), nullptr);
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(library(p), before);
}

TEST_F(SeekMakeCardTest, MakeCardConjuresIntoTheHandAndUndoDeletesThem)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Make Hand");
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    const int handBefore = int(hand->getCards().size());
    const QList<int> before = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_EQ(int(hand->getCards().size()), handBefore + 2);
    for (int i = handBefore; i < handBefore + 2; ++i) {
        EXPECT_EQ(hand->getCards().at(i)->getName(), QString("Test Cheap"));
        EXPECT_FALSE(hand->getCards().at(i)->getFaceDown());
        EXPECT_FALSE(hand->getCards().at(i)->getDestroyOnZoneChange()); // a real card, not a token
    }
    EXPECT_EQ(library(p), before);
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(int(hand->getCards().size()), handBefore);
}

TEST_F(SeekMakeCardTest, MakeCardIntoTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Make Grave");
    Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
    const int before = int(grave->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    // the spell itself goes to the graveyard too
    int cheap = 0;
    for (const Server_Card *card : grave->getCards()) {
        cheap += card->getName() == "Test Cheap";
    }
    EXPECT_EQ(cheap, 1);
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(int(grave->getCards().size()), before);
}

TEST_F(SeekMakeCardTest, MakeCardOntoTheBattlefieldAndUndoDeletesThem)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Make Field");
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    const int before = int(table->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_EQ(int(table->getCards().size()), before + 2);
    for (int i = before; i < before + 2; ++i) {
        EXPECT_EQ(table->getCards().at(i)->getName(), QString("Test Cheap"));
        EXPECT_FALSE(table->getCards().at(i)->getDestroyOnZoneChange());
        EXPECT_EQ(table->getCards().at(i)->getY(), 0); // creature row
        EXPECT_EQ(table->getCards().at(i)->getX(), (i - before) * 3);
    }
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(int(table->getCards().size()), before);
}

TEST_F(SeekMakeCardTest, MakeCardOntoTheBattlefieldUsesTheRowOfItsTypes)
{
    startGame();
    Server_Player *p = players[0];
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    const struct
    {
        const char *spell;
        const char *made;
        int row;
    } cases[] = {{"Test Make Artifact", "Test Trinket", 1}, {"Test Make Land", "Test Forest", 2}};
    for (const auto &c : cases) {
        Server_Card *spell = cast(p, c.spell);
        const int before = int(table->getCards().size());
        GameEventStorage ges;
        ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
        ASSERT_EQ(int(table->getCards().size()), before + 1) << c.spell;
        const Server_Card *card = table->getCards().last();
        EXPECT_EQ(card->getName(), QString(c.made));
        EXPECT_EQ(card->getY(), c.row) << c.spell;
        EXPECT_EQ(card->getX(), 0) << c.spell;
    }
}

TEST_F(SeekMakeCardTest, MakeCardOfAnUnknownNameIsRefused)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Make Missing");
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    const int handBefore = int(hand->getCards().size());
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(int(hand->getCards().size()), handBefore);
}

TEST_F(SeekMakeCardTest, AutomationOffMovesNothing)
{
    automate = false;
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Seek Land");
    const QList<int> before = library(p);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(library(p), before);
}

TEST_F(SeekMakeCardTest, TheRealLinksAreAutomated)
{
    if (realScript("s/skyshroud_lookout.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    int found = 0;
    for (const auto &real : kRealFiles) {
        const rules::CardScript script = rules::CardScript::parse(realScript(real[0]));
        ASSERT_FALSE(script.faces.isEmpty()) << real[0];
        const rules::CardFace &face = script.faces[0];
        QList<rules::ScriptAbility> links = face.abilities;
        for (const QString &value : face.svars) {
            links.append(rules::ScriptAbility::parse(value));
        }
        for (const rules::ScriptAbility &link : links) {
            if (link.api == QLatin1String("Seek") || (link.api == QLatin1String("MakeCard") && link.has("Name"))) {
                ++found;
                EXPECT_EQ(rules::checkAbilityLink(link, false, &face.svars), QStringList{})
                    << real[0] << ": " << link.api.toStdString();
            }
        }
    }
    EXPECT_GE(found, 3);
}

TEST_F(SeekMakeCardTest, TheRealPonderIsConjuredIntoTheHand)
{
    if (realScript("p/ponder.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = cast(p, "Test Make Ponder");
    Server_CardZone *hand = p->getZones().value(ZoneNames::HAND);
    const int handBefore = int(hand->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_EQ(int(hand->getCards().size()), handBefore + 1);
    EXPECT_EQ(hand->getCards().last()->getName(), QString("Ponder"));
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(int(hand->getCards().size()), handBefore);
}
