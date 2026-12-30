/** @file train_t8_585_day_and_night_test.cpp
 *  @brief Day and night (CR 730): a Daybound permanent starts day as it enters, a turn without spells turns day
 *         to night and shows the Nightbound face, two spells turn it back, a DayTime effect transforms the bound
 *         permanents with its resolve and undo puts them back, and a bound permanent refuses an ordinary transform.
 *         Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"cathar", "Name:Test Cathar\nManaCost:1 W\nTypes:Creature Human Soldier\nPT:2/2\nK:Daybound\n"
               "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
               "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Brute\nTypes:Creature Werewolf\nPT:3/2\n"
               "K:Nightbound\n"},
    {"howler", "Name:Test Howler\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\nK:Daybound\n"
               "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Howl\nTypes:Creature Werewolf\nPT:3/3\n"
               "K:Nightbound\nK:etbCounter:P1P1:2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1\n"},
    {"night", "Name:Test Night\nManaCost:1 B\nTypes:Sorcery\nA:SP$ DayTime | Value$ Night\n"},
    {"day", "Name:Test Day\nManaCost:1 W\nTypes:Sorcery\nA:SP$ DayTime | Value$ Day\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cathar", "Test Cathar", "Test Howler", "Test Bear", "Test Bolt", "Test Bolt",
                             "Test Night", "Test Day"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DayAndNightTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || QString::fromLatin1(from) == QString::fromLatin1(to)) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Activates ability @p index of @p card and resolves the ability on the stack.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        ASSERT_EQ(send(player, command), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(resolveCmd(player, ability), Response::RespOk);
    }

    /// The Cathar enters through a game command, so the enter replacement runs: it makes it day.
    Server_Card *enterCathar(Server_Player *player)
    {
        Server_Card *cathar = place(player, "Test Cathar", ZoneNames::HAND);
        EXPECT_NE(cathar, nullptr);
        if (cathar) {
            EXPECT_EQ(moveCmd(player, {cathar}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        }
        return cathar;
    }

    QString faceName(const Server_Card *card) const
    {
        const rules::CardFace *face = serverrules::faceOf(server.library, card);
        return face ? face->name : QStringLiteral("<none>");
    }
};

// A Daybound permanent entering with neither day nor night makes it day (CR 702.145a).
TEST_F(DayAndNightTest, ADayboundPermanentEnteringStartsDay)
{
    startGame();
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
    Server_Card *cathar = enterCathar(players[0]);
    ASSERT_NE(cathar, nullptr);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    EXPECT_EQ(faceName(cathar), "Test Cathar") << "it enters on its day face";
}

// A turn with no spells turns day to night and shows the Nightbound back face (CR 730.2).
TEST_F(DayAndNightTest, AQuietTurnMakesItNightAndTurnsTheBoundPermanent)
{
    startGame();
    Server_Card *cathar = enterCathar(players[0]);
    ASSERT_NE(cathar, nullptr);
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    EXPECT_EQ(faceName(cathar), "Test Brute");
}

// Two spells in the outgoing player's turn turn night back to day (CR 730.2), one spell does not.
TEST_F(DayAndNightTest, TwoSpellsMakeItDayAgain)
{
    startGame();
    Server_Card *cathar = enterCathar(players[0]);
    ASSERT_NE(cathar, nullptr);
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk); // quiet turn: night
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    ASSERT_EQ(faceName(cathar), "Test Brute");

    // One spell is neither: it stays night.
    Server_Card *one = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(one, nullptr);
    ASSERT_EQ(moveCmd(players[1], {one}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(nextTurnCmd(players[1]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    EXPECT_EQ(faceName(cathar), "Test Brute");

    // Two spells in the turn that ends: day again, and the Cathar turns back.
    for (int i = 0; i < 2; ++i) {
        Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
        ASSERT_NE(bolt, nullptr);
        ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    }
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    EXPECT_EQ(faceName(cathar), "Test Cathar");
}

// A DayTime effect turns every bound permanent with its resolve, and undo puts both back (one unit).
TEST_F(DayAndNightTest, ADayTimeEffectTurnsBoundPermanentsAndUndoPutsThemBack)
{
    startGame();
    Server_Card *cathar = enterCathar(players[0]);
    ASSERT_NE(cathar, nullptr);
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    Server_Card *night = place(players[0], "Test Night", ZoneNames::STACK);
    ASSERT_NE(night, nullptr);
    ASSERT_EQ(resolveCmd(players[0], night), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    EXPECT_EQ(faceName(cathar), "Test Brute");
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    EXPECT_EQ(faceName(cathar), "Test Cathar");
}

// While it is day or night a Daybound permanent only turns as day/night changes, not to a SetState Transform
// (CR 702.145d).
TEST_F(DayAndNightTest, ADayboundPermanentRefusesAnOrdinaryTransform)
{
    startGame();
    Server_Card *cathar = enterCathar(players[0]);
    ASSERT_NE(cathar, nullptr);
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    activateAndResolve(players[0], cathar, 0);
    EXPECT_EQ(faceName(cathar), "Test Cathar");
}

// CR 702.145b: entering at night, the permanent is on its night face before its enter replacements are read, so the
// night face's own "enters with counters" applies.
TEST_F(DayAndNightTest, ADayboundPermanentEnteringAtNightReadsItsNightFaceForEnterReplacements)
{
    startGame();
    Server_Card *cathar = enterCathar(players[0]);
    ASSERT_NE(cathar, nullptr);
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk); // quiet turn: night
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    Server_Card *howler = place(players[1], "Test Howler", ZoneNames::HAND);
    ASSERT_NE(howler, nullptr);
    ASSERT_EQ(moveCmd(players[1], {howler}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(faceName(howler), "Test Howl");
    EXPECT_EQ(howler->getCounter(howler->counterIdForType("P1P1")), 2);
}

// #4649: a phased-out permanent is treated as though it does not exist (CR 702.26b), so it does not transform as it
// becomes night. It phases in still on its day face while it is night, and transforms then: a daybound permanent
// transforms any time it is night (CR 702.145c).
TEST_F(DayAndNightTest, APhasedOutDayboundPermanentTransformsWhenItPhasesIn)
{
    startGame();
    Server_Card *cathar = enterCathar(players[0]);
    ASSERT_NE(cathar, nullptr);
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    {
        GameEventStorage ges;
        ASSERT_FALSE(phasing::phaseOut(ges, cathar).isEmpty());
    }
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk); // quiet turn: night
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    ASSERT_TRUE(cathar->getPhasedOut());
    EXPECT_NE(cathar->getActiveFace(), QStringLiteral("Test Brute")) << "a phased-out permanent does not transform";

    ASSERT_EQ(nextTurnCmd(players[1]), Response::RespOk); // player 0's untap step phases it in; still night
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    ASSERT_FALSE(cathar->getPhasedOut());
    EXPECT_EQ(faceName(cathar), "Test Brute") << "it transforms as it phases in at night";
}

// #4649: a new game has no last turn. The turn history of the game before must not carry over, or the new game's
// first turn reads the old game's casts (CR 730.2 reads the previous turn's spells). A guard: the first nextTurn()
// also replaces the last turn, so this passes without resetRulesForNewGame clearing it too.
TEST_F(DayAndNightTest, ANewGameForgetsTheLastTurnOfTheGameBefore)
{
    startGame();
    for (int i = 0; i < 2; ++i) {
        Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
        ASSERT_NE(bolt, nullptr);
        ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    }
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_TRUE(game->aPlayerCastTwoSpellsLastTurn());
    ASSERT_FALSE(game->noSpellsCastLastTurn());

    game->beginNewGame(nullptr);

    EXPECT_FALSE(game->aPlayerCastTwoSpellsLastTurn());
    EXPECT_TRUE(game->noSpellsCastLastTurn());
}

} // namespace
