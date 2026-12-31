/** @file copy_token_test.cpp
 *  @brief CopyPermanent | ValidTgts$ <token>: a targeted token made by a token script, a token copy, or a copy with its
 *         own exceptions is copied with its copiable values and the link's exceptions (CR 707.2/707.9); a face-down
 *         token stays refused; a nontoken target still works; real sample card scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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

/// The real script of @p file ("r/rootborn_defenses.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"dup", "Name:Test Dup\nManaCost:1 G\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Permanent.token+YouCtrl\n"},
    {"dup2", "Name:Test Dup Two\nManaCost:1 G\nTypes:Sorcery\n"
             "A:SP$ CopyPermanent | ValidTgts$ Permanent.token+YouCtrl | NumCopies$ 2 | TokenTapped$ True\n"},
    {"dupx", "Name:Test Dup Exception\nManaCost:1 G\nTypes:Sorcery\n"
             "A:SP$ CopyPermanent | ValidTgts$ Permanent.token+YouCtrl | AddTypes$ Artifact\n"},
    {"dupany", "Name:Test Dup Any\nManaCost:1 G\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Permanent\n"},
    {"doubler", "Name:Test Creature Doubler\nManaCost:4\nTypes:Enchantment\n"
                "R:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Creature.YouCtrl | ReplaceWith$ Twice\n"
                "SVar:Twice:DB$ ReplaceToken | Type$ Amount | Amount$ Twice\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"land", "Name:Test Land\nTypes:Land\n"},
    // Landfall: a token, or with six or more lands a copy of this creature instead (made-up face).
    {"swarm", "Name:Test Swarm\nManaCost:2 G\nTypes:Creature Insect\nPT:1/1\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | "
              "TriggerZones$ Battlefield | Execute$ TrigBranch | TriggerDescription$ Landfall\n"
              "SVar:TrigBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE6 | "
              "TrueSubAbility$ DBCopy | FalseSubAbility$ DBToken\n"
              "SVar:DBCopy:DB$ CopyPermanent | Defined$ Self\n"
              "SVar:DBToken:DB$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_test_saproling | TokenOwner$ You\n"
              "SVar:X:Count$Valid Land.YouCtrl\n"},
};

const char *kTokens[][2] = {
    {"g_1_1_test_saproling",
     "Name:Test Saproling Token\nManaCost:no cost\nColors:green\nTypes:Creature Saproling\nPT:1/1\nOracle:\n"},
    {"c_a_test_treasure", "Name:Test Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\nOracle:\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Dup", "Test Dup Two", "Test Dup Exception", "Test Dup Any", "Test Creature Doubler", "Test Swarm"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Land", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyTokenTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &token : kTokens) {
            server.library.addTokenScript(token[0], token[1]);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A token from the test token script @p key (or a scriptless manual token when @p key is empty).
    Server_Card *token(Server_Player *player, const QString &name, const QString &key, const QString &pt = "1/1")
    {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        GameEventStorage ges;
        Server_Card *card = player->createTokenCard(table, {name, QString()}, table->getCards().size(), 0, QString(),
                                                    true, ges, false, "g", pt);
        if (!key.isEmpty()) {
            card->setTokenScript(key);
        }
        return card;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// Plays the first @p name from the library to the battlefield with a client's move command (a land drop's trigger is
/// offered on the stack).
#define ENTER(name)                                                                                                    \
    do {                                                                                                               \
        Server_Card *entering = put(players[0], name, ZoneNames::HAND);                                                \
        ASSERT_NE(entering, nullptr);                                                                                  \
        GameCommand command;                                                                                           \
        auto *move = command.MutableExtension(Command_MoveCard::ext);                                                  \
        move->set_start_player_id(players[0]->getPlayerId());                                                          \
        move->set_start_zone(ZoneNames::HAND);                                                                         \
        move->mutable_cards_to_move()->add_card()->set_card_id(entering->getId());                                     \
        move->set_target_player_id(players[0]->getPlayerId());                                                         \
        move->set_target_zone(ZoneNames::TABLE);                                                                       \
        move->set_x(0);                                                                                                \
        move->set_y(0);                                                                                                \
        ResponseContainer enterRc(0);                                                                                  \
        GameEventStorage enterGes;                                                                                     \
        ASSERT_EQ(players[0]->processGameCommand(command, enterRc, enterGes), Response::RespOk);                       \
        enterGes.sendToGame(game);                                                                                     \
    } while (false)

/// Casts the first @p spell in hand of @p player targeting @p target and resolves it.
#define CAST(spellVar, name, target, ges)                                                                              \
    Server_Card *spellVar = put(players[0], name, ZoneNames::STACK);                                                   \
    ASSERT_NE(spellVar, nullptr);                                                                                      \
    ASSERT_EQ(arrow(players[0], spellVar, target), Response::RespOk);                                                  \
    GameEventStorage ges

/// The offered trigger on @p player's stack that came last, or null.
static Server_Card *lastOffer(Server_Player *player)
{
    Server_Card *found = nullptr;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        found = card->isOfferedTrigger() ? card : found;
    }
    return found;
}

// webatrice#363: a landfall trigger (token below six lands, a copy of the source from six) with a token doubler that
// entered after the trigger source.
TEST_F(CopyTokenTest, LandfallTokenBranchWithADoublerEnteredAfterTheSource)
{
    startGame();
    put(players[0], "Test Swarm", ZoneNames::TABLE);
    put(players[0], "Test Creature Doubler", ZoneNames::TABLE);
    ENTER("Test Land");
    Server_Card *offer = lastOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 2);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Swarm"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 0);
}

TEST_F(CopyTokenTest, LandfallCopyBranchWithADoublerEnteredAfterTheSource)
{
    startGame();
    put(players[0], "Test Swarm", ZoneNames::TABLE);
    put(players[0], "Test Creature Doubler", ZoneNames::TABLE);
    for (int i = 0; i < 6; ++i) {
        ENTER("Test Land");
    }
    Server_Card *offer = lastOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Swarm"), 3); // the doubler makes two copies
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Swarm"), 1);
}

TEST_F(CopyTokenTest, LandfallCopyBranchWithoutADoubler)
{
    startGame();
    put(players[0], "Test Swarm", ZoneNames::TABLE);
    for (int i = 0; i < 6; ++i) {
        ENTER("Test Land");
    }
    Server_Card *offer = lastOffer(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Swarm"), 2);
}

TEST_F(CopyTokenTest, SupportCheckTracksTheHandler)
{
    using rules::ScriptAbility;
    const auto reasons = [](const QString &line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Permanent.token+YouCtrl").isEmpty());
    // A Branch side is gated by the resolver before the copy is planned, so the condition keys don't refuse it.
    const QMap<QString, QString> svars{{"X", "Count$Valid Land.YouCtrl"}};
    EXPECT_TRUE(
        rules::checkAbilityLink(ScriptAbility::parse("DB$ CopyPermanent | Defined$ Self | ConditionCheckSVar$ X | "
                                                     "ConditionSVarCompare$ GE6"),
                                false, &svars)
            .isEmpty());
    // Exceptions are applied to a copied token too, like any other copied permanent (CR 707.9).
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Permanent.token+YouCtrl | AddTypes$ Artifact").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature.token | SetPower$ 4 | SetToughness$ 4").isEmpty());
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature.YouCtrl | AddTypes$ Artifact").isEmpty());
}

TEST_F(CopyTokenTest, CopiesATreasureTokenWithTheSameScriptAndUndoRemovesIt)
{
    startGame();
    Server_Card *treasure = token(players[0], "Test Treasure Token", "c_a_test_treasure", QString());
    treasure->setTapped(true); // not copied
    ASSERT_TRUE(treasure->setCounterByType("charge", 2));
    CAST(spell, "Test Dup", treasure, ges);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Treasure Token"), 2);
    const Server_Card *made = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    ASSERT_NE(made, treasure);
    EXPECT_EQ(made->getTokenScript(), QString("c_a_test_treasure"));
    EXPECT_TRUE(made->getCopyOf().isEmpty());
    EXPECT_FALSE(made->getTapped());
    EXPECT_TRUE(made->getCounters().isEmpty()); // counters are not copiable
    EXPECT_TRUE(serverrules::factsOf(server.library, made, true).isToken);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Treasure Token"), 1);
}

TEST_F(CopyTokenTest, CopiesASaprolingTwiceTappedAndUndoRemovesBoth)
{
    startGame();
    Server_Card *sap = token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    CAST(spell, "Test Dup Two", sap, ges);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 3);
    const auto cards = players[0]->getZones().value(ZoneNames::TABLE)->getCards();
    for (int i = 1; i < 3; ++i) {
        EXPECT_TRUE(cards[i]->getTapped());
        EXPECT_EQ(cards[i]->getPT(), QString("1/1"));
        EXPECT_EQ(cards[i]->getTokenScript(), QString("g_1_1_test_saproling"));
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 1);
}

TEST_F(CopyTokenTest, CopiesATokenThatIsACopyOfACard)
{
    startGame();
    Server_Card *copyToken = token(players[0], "Test Bear", QString(), "2/2");
    copyToken->setCopyOf("Test Bear");
    CAST(spell, "Test Dup", copyToken, ges);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    const Server_Card *made = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(made->getCopyOf(), QString("Test Bear"));
    EXPECT_TRUE(made->getTokenScript().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, made, true).isToken);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CopyTokenTest, ATokenDoublerDoublesTheCopies)
{
    startGame();
    put(players[0], "Test Creature Doubler", ZoneNames::TABLE);
    Server_Card *sap = token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    CAST(spell, "Test Dup", sap, ges);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 1);
}

TEST_F(CopyTokenTest, LinkExceptionsOnAScriptTokenAreApplied)
{
    startGame();
    Server_Card *sap = token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    CAST(spell, "Test Dup Exception", sap, ges);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 2);
    const Server_Card *made = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(made->getCopyOf(), QString("Test Saproling Token"));
    EXPECT_EQ(made->getCopyMods().addTypes, QStringList{"Artifact"});
    EXPECT_TRUE(serverrules::factsOf(server.library, made, true).types.contains("Artifact"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Saproling Token"), 1);
}

TEST_F(CopyTokenTest, FaceDownTokenStaysRefused)
{
    startGame();
    Server_Card *down = token(players[0], "Test Saproling Token", "g_1_1_test_saproling");
    down->setFaceDown(true);
    CAST(spell, "Test Dup", down, ges);
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(CopyTokenTest, ACopyWithItsOwnExceptionsIsCopiedWithThem)
{
    startGame();
    Server_Card *modded = token(players[0], "Test Bear", QString(), "2/2");
    modded->setCopyOf("Test Bear");
    CardRulesState::CopyMods mods;
    mods.nonLegendary = true;
    modded->setCopyMods(mods);
    CAST(spell, "Test Dup", modded, ges);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    const Server_Card *made = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(made->getCopyOf(), QString("Test Bear"));
    EXPECT_TRUE(made->getCopyMods().nonLegendary);
}

TEST_F(CopyTokenTest, ANontokenTargetStillWorks)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    CAST(spell, "Test Dup Any", bear, ges);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    const Server_Card *made = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(made->getCopyOf(), QString("Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CopyTokenTest, SampleCardScriptsThroughTheSupportCheck)
{
    const char *cards[] = {"c/caretakers_talent",
                           "c/city_of_death",
                           "d/dutiful_replicator",
                           "e/esikas_chariot",
                           "a/a_esikas_chariot",
                           "g/ghired_mirror_of_the_wilds",
                           "j/jurati_octomancer",
                           "o/oltec_matterweaver",
                           "r/replicator",
                           "r/romana_ii",
                           "r/rootcast_apprenticeship",
                           "s/specimen_collector",
                           "t/tawnos_solemn_survivor",
                           "t/three_blind_mice",
                           "w/worldwalker_helm",
                           "f/for_the_common_good",
                           "h/hazel_of_the_rootbloom"};
    bool any = false;
    for (const char *card : cards) {
        const QString script = realScript(QString("%1.txt").arg(card));
        if (script.isEmpty()) {
            continue;
        }
        any = true;
        QStringList bad;
        QMap<QString, QString> svars;
        for (const QString &line : script.split('\n')) {
            if (line.startsWith("SVar:")) {
                svars.insert(line.section(':', 1, 1), line.section(':', 2).trimmed());
            }
        }
        for (const QString &line : script.split('\n')) {
            const QString text = line.startsWith("SVar:") ? line.section(':', 2) : line.section(':', 1);
            if (!text.contains("CopyPermanent")) {
                continue;
            }
            const auto reasons = rules::checkAbilityLink(rules::ScriptAbility::parse(text.trimmed()), false, &svars);
            std::cout << card
                      << (reasons.isEmpty() ? " SUPPORTED: " : " MANUAL [" + reasons.join(",") + "]: ").toStdString()
                      << text.left(110).toStdString() << "\n";
            EXPECT_FALSE(reasons.contains("source:CopyPermanent.token")) << card;
        }
    }
    if (!any) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
}

} // namespace
