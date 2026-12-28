/** @file may_play_live_limit_test.cpp
 *  @brief LIVE-LIMIT: MayPlayLimit$ 1 on a permanent's own static (not an Effect's), naming every matching card in
 *         a zone rather than a remembered/exiled set (Muldrotha, Karador), and binding X from the board for a
 *         selector that uses it (Maralen, Fae Ascendant). Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:3\nTypes:Creature Giant\nPT:5/5\n"},
    {"karador",
     "Name:Test Karador\nManaCost:2 B\nTypes:Legendary Creature\nPT:3/4\n"
     "S:Mode$ Continuous | Affected$ Creature.nonLand+YouCtrl | Condition$ PlayerTurn | MayPlay$ True | "
     "MayPlayLimit$ 1 | EffectZone$ Battlefield | AffectedZone$ Graveyard\n"},
    {"maralen",
     "Name:Test Maralen\nManaCost:2 U\nTypes:Legendary Creature\nPT:2/3\n"
     "S:Mode$ Continuous | Affected$ Card.nonLand+cmcLEX | MayPlay$ True | MayPlayLimit$ 1 | "
     "MayPlayWithoutManaCost$ True | EffectZone$ Battlefield | AffectedZone$ Exile\n"
     "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 2\n"},
    // Chainer's real script holds this line on the Effect of its activated ability; the cast/resolve/undo test uses
    // the same MayPlay static on the card itself so a copy entering/leaving the battlefield makes the live offers.
    {"chainer", "Name:Chainer, Nightmare Adept\nManaCost:2 B R\nTypes:Legendary Creature Human Minion\nPT:3/2\n"
                "S:Mode$ Continuous | Affected$ Creature.nonLand+YouCtrl | MayPlay$ True | MayPlayLimit$ 1 | "
                "EffectZone$ Battlefield | AffectedZone$ Graveyard\n"},
};

/// The real scripts of the example cards, read from FORGE_CARDSFOLDER when it is set.
bool loadForgeScript(rules::CardScriptLibrary &library, const char *relative)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    QFile file(QDir(folder).filePath(QString::fromLatin1(relative)));
    if (folder.isEmpty() || !file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    library.addScript(QString::fromLatin1(relative), QString::fromUtf8(file.readAll()));
    return true;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Bear", "Test Giant", "Test Karador", "Test Maralen"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// A deck for one example card: several copies of it, graveyard material and filler.
std::string makeDeckWith(const QString &cardName)
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard(cardName, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bolt", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class MayPlayLiveLimitTest : public ::testing::Test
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
        startGameWith(makeDeck());
    }

    void startGameWith(const std::string &deckText)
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
            cmd.set_deck(deckText);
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

    /// Moves the first card called @p name between zones outside any command (not a play); returns the moved card.
    Server_Card *place(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    /// A manual Command_MoveCard through the command path, as a client sends it: spends a listed permission.
    Response::ResponseCode play(Server_Player *player, const char *fromZone, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::TABLE);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p card from the hand on its owner's stack through the command path, as casting it does.
    Response::ResponseCode cast(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer resolveRc(0);
        const auto response = player->cmdResolveCard(cmd, resolveRc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// The player's whole play state, as the client is shown it.
    std::string playState(int playerId)
    {
        ServerInfo_PlayerProperties props;
        props.set_player_id(playerId);
        serverrules::fillPlayState(game, playerId, props);
        return props.play_state().DebugString();
    }

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    Server_Player *activePlayer()
    {
        return players[game->getActivePlayer()];
    }

    /// Casts a second copy of @p cardName (the first was put on the battlefield with the permission already
    /// active), resolves it and undoes the resolve; the play state must be what it was before the resolve.
    void expectCastResolveUndoKeepsPlayState(const QString &cardName)
    {
        Server_Player *p = activePlayer();
        const int id = p->getPlayerId();
        Server_Card *castCopy = place(p, cardName, ZoneNames::DECK, ZoneNames::HAND);
        ASSERT_NE(castCopy, nullptr);
        ASSERT_EQ(cast(p, castCopy), Response::RespOk);
        Server_Card *spell = zone(p, ZoneNames::STACK)->getCards().last();
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(spell->getName(), cardName);
        ASSERT_FALSE(permissions(id).isEmpty()) << "the static offers a graveyard card before the resolve";
        const std::string before = playState(id);
        const int recordsBefore = game->resolveRecordCount();
        GameEventStorage ges;
        ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
        ASSERT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 0);
        // A second copy of a legendary card is put into its owner's graveyard as a state-based action: undo both
        // the resolve and what followed it, like the undo probe does.
        int firstNewRecord = -1;
        for (int i = recordsBefore; i < game->resolveRecordCount(); ++i) {
            const ResolveRecord &record = game->resolveRecordAt(i);
            if (!record.step) {
                firstNewRecord = record.id;
                break;
            }
        }
        ASSERT_GE(firstNewRecord, 0);
        Command_UndoResolve cmd;
        cmd.set_to_record_id(firstNewRecord);
        ResponseContainer undoRc(0);
        GameEventStorage undone;
        ASSERT_EQ(p->cmdUndoResolve(cmd, undoRc, undone), Response::RespOk);
        EXPECT_EQ(playState(id), before);
    }
};

// Karador's shape: a card's own static naming every matching card in a zone (not a remembered/exiled set).
TEST_F(MayPlayLiveLimitTest, OneGraveyardCardPerTurnIsOfferedAndSpendingOneHidesTheOthers)
{
    startGame();
    Server_Player *p = activePlayer();
    const int id = p->getPlayerId();
    place(p, "Test Karador", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bear1 = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *bear2 = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);

    auto perms = permissions(id);
    ASSERT_EQ(perms.size(), 2) << "both graveyard creatures should be offered";
    EXPECT_EQ(perms[0].limitGroup, perms[1].limitGroup);
    EXPECT_GT(perms[0].limitGroup, 0);
    EXPECT_EQ(perms[0].duration, serverrules::PlayDuration::ThisTurn);

    // Playing one spends the whole group: the other disappears too, for the rest of the turn.
    EXPECT_EQ(play(p, ZoneNames::GRAVE, bear1), Response::RespOk);
    EXPECT_TRUE(permissions(id).isEmpty());

    // The opponent's turn, then back to this player's turn: the limit resets.
    ASSERT_EQ(nextTurn(p), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1 - id]), Response::RespOk);
    perms = permissions(id);
    ASSERT_EQ(perms.size(), 1);
    EXPECT_EQ(perms[0].cardId, bear2->getId());
}

// Not the active player's turn: Condition$ PlayerTurn keeps the permission off.
TEST_F(MayPlayLiveLimitTest, ConditionPlayerTurnGatesTheLimitedStatic)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    place(p, "Test Karador", ZoneNames::DECK, ZoneNames::TABLE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_EQ(permissions(p->getPlayerId()).size(), 1);

    ASSERT_EQ(nextTurn(p), Response::RespOk); // now the opponent's turn
    EXPECT_TRUE(permissions(p->getPlayerId()).isEmpty());
    EXPECT_TRUE(permissions(other->getPlayerId()).isEmpty()); // Karador's controller is still p, not the opponent
}

// Maralen's shape: X in the selector (cmcLEX) is bound from the board each time, and still shares one live-limit
// group across every card it ends up matching.
TEST_F(MayPlayLiveLimitTest, XIsBoundFromTheBoardAndTheGroupIsStillShared)
{
    startGame();
    Server_Player *p = activePlayer();
    const int id = p->getPlayerId();
    place(p, "Test Maralen", ZoneNames::DECK, ZoneNames::TABLE); // one creature YouCtrl: X == 1
    Server_Card *cheapInExile = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);  // cmc 1
    Server_Card *costlyInExile = place(p, "Test Giant", ZoneNames::DECK, ZoneNames::EXILE); // cmc 3

    auto perms = permissions(id);
    ASSERT_EQ(perms.size(), 1) << "only the cmc-1 card is at or under X == 1";
    EXPECT_EQ(perms[0].cardId, cheapInExile->getId());

    // Two more creatures YouCtrl raise X to 3: the board is re-read live, with no new static line.
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    perms = permissions(id);
    ASSERT_EQ(perms.size(), 2) << "X now covers the cmc-3 card too";

    // Still one live-limit group: playing the cmc-1 card spends the permission on the cmc-3 one as well.
    EXPECT_EQ(play(p, ZoneNames::EXILE, cheapInExile), Response::RespOk);
    EXPECT_TRUE(permissions(id).isEmpty());
    EXPECT_NE(costlyInExile, nullptr);
}

// #4496: a read must not store the live-limit offers as grants. A second read with no command between must not
// change the book (grants, limit members, budgets or live groups).
TEST_F(MayPlayLiveLimitTest, ReadingPermissionsTwiceWithoutACommandLeavesTheBookUnchanged)
{
    startGame();
    Server_Player *p = activePlayer();
    const int id = p->getPlayerId();
    place(p, "Test Karador", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE), nullptr);

    const auto first = permissions(id);
    ASSERT_EQ(first.size(), 1);
    EXPECT_TRUE(game->getPlayBook().all().isEmpty()) << "a live-limit offer is derived, not a stored grant";
    const auto afterFirstRead = gamestate::GameStateSnapshot::capture(game);

    const auto second = permissions(id);
    ASSERT_EQ(second.size(), 1);
    EXPECT_EQ(second.first().cardId, first.first().cardId);
    EXPECT_EQ(second.first().limitGroup, first.first().limitGroup);
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
    const auto afterSecondRead = gamestate::GameStateSnapshot::capture(game);
    EXPECT_TRUE(afterFirstRead.sameAs(afterSecondRead));
    EXPECT_TRUE(gamestate::GameStateDelta::diff(afterFirstRead, afterSecondRead).isEmpty());
}

// #4496: a card put back into the graveyard from the library (a mill redone after its undo) is a fresh offer, not a
// card played out of the graveyard and returned.
TEST_F(MayPlayLiveLimitTest, ACardMilledIntoTheGraveyardAgainAfterLeavingIsOfferedAgain)
{
    startGame();
    Server_Player *p = activePlayer();
    const int id = p->getPlayerId();
    place(p, "Test Karador", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *giant = place(p, "Test Giant", ZoneNames::DECK, ZoneNames::GRAVE);
    ASSERT_NE(giant, nullptr);
    const auto first = permissions(id);
    ASSERT_EQ(first.size(), 1);
    EXPECT_EQ(first.first().cardId, giant->getId());

    ASSERT_NE(place(p, "Test Giant", ZoneNames::GRAVE, ZoneNames::DECK), nullptr);
    EXPECT_TRUE(permissions(id).isEmpty());

    Server_Card *remilled = place(p, "Test Giant", ZoneNames::DECK, ZoneNames::GRAVE);
    ASSERT_NE(remilled, nullptr);
    const auto again = permissions(id);
    ASSERT_EQ(again.size(), 1);
    EXPECT_EQ(again.first().cardId, remilled->getId());
}

// #4496: the example cards' live `MayPlayLimit$ 1` statics: casting and resolving a second copy adds its source to
// the permission list, and undoing the resolve must give back the play state there was before it.
TEST_F(MayPlayLiveLimitTest, ChainerNightmareAdeptCastResolveUndoRestoresPlayState)
{
    startGameWith(makeDeckWith(QStringLiteral("Chainer, Nightmare Adept")));
    Server_Player *p = activePlayer();
    place(p, "Chainer, Nightmare Adept", ZoneNames::DECK, ZoneNames::TABLE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    expectCastResolveUndoKeepsPlayState(QStringLiteral("Chainer, Nightmare Adept"));
}

TEST_F(MayPlayLiveLimitTest, LurrusOfTheDreamDenCastResolveUndoRestoresPlayState)
{
    if (!loadForgeScript(server.library, "l/lurrus_of_the_dream_den.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGameWith(makeDeckWith(QStringLiteral("Lurrus of the Dream-Den")));
    Server_Player *p = activePlayer();
    place(p, "Lurrus of the Dream-Den", ZoneNames::DECK, ZoneNames::TABLE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    expectCastResolveUndoKeepsPlayState(QStringLiteral("Lurrus of the Dream-Den"));
}

TEST_F(MayPlayLiveLimitTest, SerraParagonCastResolveUndoRestoresPlayState)
{
    if (!loadForgeScript(server.library, "s/serra_paragon.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGameWith(makeDeckWith(QStringLiteral("Serra Paragon")));
    Server_Player *p = activePlayer();
    place(p, "Serra Paragon", ZoneNames::DECK, ZoneNames::TABLE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    expectCastResolveUndoKeepsPlayState(QStringLiteral("Serra Paragon"));
}

TEST_F(MayPlayLiveLimitTest, KaghaShadowArchdruidCastResolveUndoRestoresPlayState)
{
    if (!loadForgeScript(server.library, "k/kagha_shadow_archdruid.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGameWith(makeDeckWith(QStringLiteral("Kagha, Shadow Archdruid")));
    Server_Player *p = activePlayer();
    place(p, "Kagha, Shadow Archdruid", ZoneNames::DECK, ZoneNames::TABLE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    expectCastResolveUndoKeepsPlayState(QStringLiteral("Kagha, Shadow Archdruid"));
}

TEST_F(MayPlayLiveLimitTest, MuldrothaTheGravetideCastResolveUndoRestoresPlayState)
{
    if (!loadForgeScript(server.library, "m/muldrotha_the_gravetide.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGameWith(makeDeckWith(QStringLiteral("Muldrotha, the Gravetide")));
    Server_Player *p = activePlayer();
    place(p, "Muldrotha, the Gravetide", ZoneNames::DECK, ZoneNames::TABLE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    expectCastResolveUndoKeepsPlayState(QStringLiteral("Muldrotha, the Gravetide"));
}

TEST_F(MayPlayLiveLimitTest, KessDissidentMageCastResolveUndoRestoresPlayState)
{
    if (!loadForgeScript(server.library, "k/kess_dissident_mage.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGameWith(makeDeckWith(QStringLiteral("Kess, Dissident Mage")));
    Server_Player *p = activePlayer();
    place(p, "Kess, Dissident Mage", ZoneNames::DECK, ZoneNames::TABLE);
    place(p, "Test Bolt", ZoneNames::DECK, ZoneNames::GRAVE);
    expectCastResolveUndoKeepsPlayState(QStringLiteral("Kess, Dissident Mage"));
}

TEST_F(MayPlayLiveLimitTest, RaulTroubleShooterCastResolveUndoRestoresPlayState)
{
    if (!loadForgeScript(server.library, "r/raul_trouble_shooter.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGameWith(makeDeckWith(QStringLiteral("Raul, Trouble Shooter")));
    Server_Player *p = activePlayer();
    place(p, "Raul, Trouble Shooter", ZoneNames::DECK, ZoneNames::TABLE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    expectCastResolveUndoKeepsPlayState(QStringLiteral("Raul, Trouble Shooter"));
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
