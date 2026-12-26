/** @file t8_340_replacement_bodies_draw_p2_test.cpp
 *  @brief t8-340-replacement-bodies-draw-p2: the Effect-held once-only Draw line ("the next time you would draw a
 *         card this turn, ... instead", ending in the self-exile tail). The draw gate runs the body and then uses the
 *         Effect up; undo restores the draw, the body's result and the Effect as one unit. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1\n"},
    {"divination", "Name:Test Divination\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 2\n"},
    // Words of Worship, made up under another name: an Effect that replaces the next draw with 5 life, then ends.
    {"worship", "Name:Test Worship\nManaCost:1\nTypes:Sorcery\n"
                "A:SP$ Effect | ReplacementEffects$ DrawReplace\n"
                "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ WordLife | Description$ x\n"
                "SVar:WordLife:DB$ GainLife | LifeAmount$ 5 | SubAbility$ ExileEffect\n"
                "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // Words of Wilding, made up under another name: the same shape with a token body.
    {"wilding", "Name:Test Wilding\nManaCost:1\nTypes:Sorcery\n"
                "A:SP$ Effect | ReplacementEffects$ DrawReplace\n"
                "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ WildToken | Description$ x\n"
                "SVar:WildToken:DB$ Token | TokenOwner$ You | TokenScript$ g_2_2_bear | SubAbility$ ExileEffect\n"
                "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
};

const char *kDiscardScripts[][2] = {
    // Words of Waste, made up under another name: the next draw makes each opponent discard a card instead.
    {"waste", "Name:Test Waste\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ Effect | ReplacementEffects$ DrawReplace\n"
              "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ WasteCard | Description$ x\n"
              "SVar:WasteCard:DB$ Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ TgtChoose | "
              "SubAbility$ ExileEffect\n"
              "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
};

const char *kTokenScripts[][2] = {
    {"g_2_2_bear", "Name:Bear\nManaCost:no cost\nColors:green\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Worship", "Test Wilding", "Test Waste", "Test Cantrip", "Test Divination"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OnceOnlyDrawBodyTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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
        for (const auto &[path, text] : kDiscardScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[path, text] : kTokenScripts) {
            server.library.addTokenScript(path, text);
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

    void startGame(bool automate = true)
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// The Effect held by @p player that carries replacement lines.
    int heldDrawReplacements(Server_Player *player) const
    {
        int held = 0;
        for (const auto &effect : game->getEffectStatics()) {
            if (effect.controllerId == player->getPlayerId() && !effect.replacements.isEmpty()) {
                ++held;
            }
        }
        return held;
    }

    /// The gap records written so far, as `code: detail`, for a failing expectation.
    QStringList gaps() const
    {
        QStringList out;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            out << gap.code + QStringLiteral(": ") + gap.detail;
        }
        return out;
    }
};

TEST_F(OnceOnlyDrawBodyTest, GainLifeReplacesTheDrawThenRetiresAndUndoRestores)
{
    startGame();
    Server_Card *worship = put(players[0], "Test Worship", ZoneNames::STACK);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    const int lifeBefore = life(players[0]);

    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], worship, cast), Response::RespOk);
    ASSERT_EQ(heldDrawReplacements(players[0]), 1);

    GameEventStorage draw;
    ASSERT_EQ(resolve(players[0], cantrip, draw), Response::RespOk);
    EXPECT_EQ(life(players[0]), lifeBefore + 5);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(heldDrawReplacements(players[0]), 0) << "the once-only Effect is used up";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(life(players[0]), lifeBefore);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(heldDrawReplacements(players[0]), 1) << "undo puts the Effect back";
}

TEST_F(OnceOnlyDrawBodyTest, TokenReplacesTheDrawThenRetires)
{
    startGame();
    Server_Card *wilding = put(players[0], "Test Wilding", ZoneNames::STACK);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    const int tableBefore = size(players[0], ZoneNames::TABLE);

    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], wilding, cast), Response::RespOk);
    GameEventStorage draw;
    ASSERT_EQ(resolve(players[0], cantrip, draw), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), tableBefore + 1) << "a Bear token instead of the card";
    EXPECT_EQ(heldDrawReplacements(players[0]), 0);
}

TEST_F(OnceOnlyDrawBodyTest, AutomationOffKeepsTheEffectLineManual)
{
    // Automation off: even creating the Effect is left to the player, so the draw replacement never runs.
    startGame(false);
    Server_Card *worship = put(players[0], "Test Worship", ZoneNames::STACK);
    GameEventStorage cast;
    EXPECT_NE(resolve(players[0], worship, cast), Response::RespOk);
    EXPECT_EQ(heldDrawReplacements(players[0]), 0);
}

TEST_F(OnceOnlyDrawBodyTest, MultiCardDrawRunsTheOnceOnlyBodyOnce)
{
    // Words of Worship active, then "draw two": the Effect replaces only the next draw and is used up, so one card
    // is drawn normally (and only 5 life is gained, not 10).
    startGame();
    Server_Card *worship = put(players[0], "Test Worship", ZoneNames::STACK);
    Server_Card *divination = put(players[0], "Test Divination", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    const int lifeBefore = life(players[0]);

    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], worship, cast), Response::RespOk);
    ASSERT_EQ(heldDrawReplacements(players[0]), 1);
    GameEventStorage draw;
    ASSERT_EQ(resolve(players[0], divination, draw), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(life(players[0]), lifeBefore + 5);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1) << "the second card is drawn normally";
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 1);
    EXPECT_EQ(heldDrawReplacements(players[0]), 0);
}

TEST_F(OnceOnlyDrawBodyTest, DiscardBodyMakesEachOpponentDiscardInsteadThenRetiresAndUndoRestores)
{
    startGame();
    Server_Card *waste = put(players[0], "Test Waste", ZoneNames::STACK);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    // One card each, so no opponent has a choice to make.
    put(players[1], "Forest", ZoneNames::HAND);
    put(players[2], "Forest", ZoneNames::HAND);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    const int oppHand1 = size(players[1], ZoneNames::HAND);
    const int oppHand2 = size(players[2], ZoneNames::HAND);
    const int oppGrave1 = size(players[1], ZoneNames::GRAVE);
    const int oppGrave2 = size(players[2], ZoneNames::GRAVE);

    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], waste, cast), Response::RespOk);
    ASSERT_EQ(heldDrawReplacements(players[0]), 1);

    GameEventStorage draw;
    ASSERT_EQ(resolve(players[0], cantrip, draw), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore) << "the draw was replaced";
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), oppHand1 - 1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), oppHand2 - 1);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), oppGrave1 + 1);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), oppGrave2 + 1);
    EXPECT_EQ(heldDrawReplacements(players[0]), 0) << "the once-only Effect is used up";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), oppHand1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), oppHand2);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), oppGrave1);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), oppGrave2);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(heldDrawReplacements(players[0]), 1) << "undo puts the Effect back";
}

TEST(DrawDiscardBodyParse, WordsOfWasteIsSupportedAndMagusStaysManual)
{
    const rules::FaceSupport waste = rules::checkSupport(
        rules::CardScript::parse(QStringLiteral(
                                     "Name:Words of Waste\nManaCost:2 B\nTypes:Enchantment\n"
                                     "A:AB$ Effect | Cost$ 1 | ReplacementEffects$ DrawReplace | SpellDescription$ x\n"
                                     "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ WasteCard | "
                                     "Description$ x\n"
                                     "SVar:WasteCard:DB$ Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ "
                                     "TgtChoose | SubAbility$ ExileEffect\n"
                                     "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | "
                                     "Destination$ Exile\n"))
            .faces[0]);
    EXPECT_FALSE(waste.vetoed) << waste.vetoReasons.join(QLatin1Char(';')).toStdString();
    ASSERT_EQ(waste.abilities.size(), 1);
    EXPECT_TRUE(waste.abilities[0].supported);

    const rules::FaceSupport magus = rules::checkSupport(
        rules::CardScript::parse(
            QStringLiteral(
                "Name:Magus of the Chains\nManaCost:1 B\nTypes:Creature Human Wizard\nPT:2/2\n"
                "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Player | ReplaceWith$ DiscardOne | "
                "NotFirstCardInDrawStep$ True | Description$ x\n"
                "SVar:DiscardOne:DB$ Discard | Defined$ ReplacedPlayer | Mandatory$ True | NumCards$ 1 | Mode$ "
                "TgtChoose | RememberDiscarded$ True | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | Defined$ ReplacedPlayer | ConditionDefined$ Remembered | ConditionPresent$ "
                "Card | ConditionCompare$ GE1 | NumCards$ 1 | SubAbility$ MillOne\n"
                "SVar:MillOne:DB$ Mill | NumCards$ 1 | Defined$ ReplacedPlayer | ConditionDefined$ Remembered | "
                "ConditionPresent$ Card | ConditionCompare$ EQ0 | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"))
            .faces[0]);
    EXPECT_TRUE(magus.vetoed) << "Magus reads the discard result and redraws: stays manual";
}

} // namespace
