/** @file may_play_exiled_with_source_test.cpp
 *  @brief An Effect's MayPlay static written with `ExiledWithSource` and `cmcLEX` instead of `IsRemembered`
 *  (the shape Maralen, Fae Ascendant uses on her own permanent static). Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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

// Instead of `Affected$ Card.IsRemembered`, the exiled cards are picked out by `ExiledWithSource` (this effect put
// them there) and `cmcLEX` (SVar X, here a plain Number$ for a deterministic test).
const char *kScripts[][2] = {
    {"pilfer",
     "Name:Test Pilfer\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Dig | Defined$ You | DigNum$ 3 | ChangeNum$ All | "
     "DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | ForgetOnMoved$ Exile\n"
     "SVar:STPlay:Mode$ Continuous | AffectedZone$ Exile,Stack | "
     "Affected$ Card.nonLand+cmcLEX+ExiledWithSource | MayPlay$ True | MayPlayLimit$ 1 | "
     "MayPlayWithoutManaCost$ True\n"
     "SVar:X:Number$2\n"},
    {"cheap", "Name:Test Cheap Nonland\nManaCost:U\nTypes:Artifact\n"}, // the only one cmc <= X = 2
    {"costly", "Name:Test Costly Nonland\nManaCost:3 U U\nTypes:Artifact\n"},
    {"land", "Name:Test A Land\nTypes:Land\n"},
    {"filler", "Name:Test Filler\nManaCost:1\nTypes:Artifact\n"},
    // MAYPLAY-LIVE: no remembered cards: every card the selector matches in the zone, now or later this turn.
    {"wills", "Name:Test Wills\nManaCost:2 R\nTypes:Sorcery\nA:SP$ Effect | StaticAbilities$ STPlay\n"
              "SVar:STPlay:Mode$ Continuous | Affected$ Card.YouCtrl | MayPlay$ True | AffectedZone$ Graveyard\n"},
    {"limited", "Name:Test Limited Wills\nManaCost:2 R\nTypes:Sorcery\nA:SP$ Effect | StaticAbilities$ STPlay\n"
                "SVar:STPlay:Mode$ Continuous | Affected$ Card.YouCtrl | MayPlay$ True | MayPlayLimit$ 1 | "
                "AffectedZone$ Graveyard\n"},
    // MAYPLAY-FACEDOWN: a permission over exile reaches the cards put there face down (Gonti, Lord of Luxury).
    {"peek", "Name:Test Peek\nManaCost:2 R\nTypes:Sorcery\nA:SP$ Effect | StaticAbilities$ STPlay\n"
             "SVar:STPlay:Mode$ Continuous | Affected$ Card.nonLand | MayPlay$ True | AffectedZone$ Exile\n"},
    // MAYPLAY-AFTERSTACK: lands stay playable, a spell must be cheap (mana value 2 or less).
    {"after", "Name:Test After Stack\nManaCost:2 R\nTypes:Sorcery\nA:SP$ Effect | StaticAbilities$ STPlay\n"
              "SVar:STPlay:Mode$ Continuous | Affected$ Card.YouCtrl | ValidAfterStack$ Spell.cmcLE2 | MayPlay$ True | "
              "AffectedZone$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Pilfer", "main");
    deck.addCard("Test Cheap Nonland", "main");
    deck.addCard("Test Costly Nonland", "main");
    deck.addCard("Test A Land", "main");
    deck.addCard("Test Wills", "main");
    deck.addCard("Test Wills", "main");
    deck.addCard("Test Peek", "main");
    deck.addCard("Test Limited Wills", "main");
    deck.addCard("Test After Stack", "main");
    for (int i = 0; i < 15; ++i) {
        deck.addCard("Test Filler", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class MayPlayExiledWithSourceTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    /// The cards among the permissions of @p playerId, by name.
    QStringList namesGranted(int playerId)
    {
        QStringList names;
        for (const serverrules::PlayPermission &p : permissions(playerId)) {
            Server_CardZone *z = game->getPlayer(p.cardPlayerId)->getZones().value(p.zone);
            names.append(z->getCard(p.cardId)->getName());
        }
        names.sort();
        return names;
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
};

TEST_F(MayPlayExiledWithSourceTest, OnlyTheNonlandCardAtOrUnderXIsGranted)
{
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Pilfer", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();

    const QList<Server_Card *> exiled = players[0]->getZones().value(ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 3);

    Server_Card *cheap = nullptr;
    for (Server_Card *card : exiled) {
        if (card->getName() == QStringLiteral("Test Cheap Nonland")) {
            cheap = card;
        }
    }
    ASSERT_NE(cheap, nullptr);

    const QList<serverrules::PlayPermission> grants = permissions(me);
    ASSERT_EQ(grants.size(), 1);
    EXPECT_EQ(grants.first().cardId, cheap->getId());
    EXPECT_GT(grants.first().limitGroup, 0);
}

TEST_F(MayPlayExiledWithSourceTest, WholeZoneGrantCoversACardThatArrivesAfterTheEffectResolved)
{
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Wills", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_EQ(namesGranted(me), QStringList{"Test Wills"}); // the spell itself, now in the graveyard
    put(players[0], "Test Cheap Nonland", ZoneNames::GRAVE);
    put(players[1], "Test Costly Nonland", ZoneNames::GRAVE); // an opponent's card: "YouCtrl" is the owner here
    EXPECT_EQ(namesGranted(me), (QStringList{"Test Cheap Nonland", "Test Wills"}));
    EXPECT_TRUE(permissions(players[1]->getPlayerId()).isEmpty());
    EXPECT_EQ(permissions(me).first().duration, serverrules::PlayDuration::WhileSource);
}

TEST_F(MayPlayExiledWithSourceTest, WholeZoneGrantEndsWithTheTurnAndUndoTakesItBack)
{
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Wills", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_FALSE(permissions(me).isEmpty());
    game->setActivePlayer(1); // the turn ends
    EXPECT_TRUE(permissions(me).isEmpty());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_TRUE(permissions(me).isEmpty());
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Wills", ZoneNames::STACK), ges2), Response::RespOk);
    ASSERT_FALSE(permissions(me).isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(permissions(me).isEmpty());
}

TEST_F(MayPlayExiledWithSourceTest, TheOpponentWhoResolvesItIsTheOneGranted)
{
    startGame();
    const int them = players[1]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Wills", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    put(players[0], "Test Cheap Nonland", ZoneNames::GRAVE);
    put(players[1], "Test Costly Nonland", ZoneNames::GRAVE);
    EXPECT_EQ(namesGranted(them), (QStringList{"Test Costly Nonland", "Test Wills"}));
    EXPECT_TRUE(permissions(players[0]->getPlayerId()).isEmpty());
}

TEST_F(MayPlayExiledWithSourceTest, LimitOfOneSharesOneGroupAcrossTheMatchingCards)
{
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Limited Wills", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    put(players[0], "Test Cheap Nonland", ZoneNames::GRAVE);
    const QList<serverrules::PlayPermission> grants = permissions(me);
    ASSERT_EQ(grants.size(), 2);
    EXPECT_GT(grants[0].limitGroup, 0);
    EXPECT_EQ(grants[0].limitGroup, grants[1].limitGroup);
}

TEST_F(MayPlayExiledWithSourceTest, ValidAfterStackLimitsSpellsAndLeavesLandsAlone)
{
    startGame();
    const int me = players[0]->getPlayerId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test After Stack", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    put(players[0], "Test Cheap Nonland", ZoneNames::GRAVE);
    put(players[0], "Test Costly Nonland", ZoneNames::GRAVE);
    put(players[0], "Test A Land", ZoneNames::GRAVE);
    // The spell itself (mana value 3) is not cheap enough; the land is not a spell at all.
    EXPECT_EQ(namesGranted(me), (QStringList{"Test A Land", "Test Cheap Nonland"}));
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

TEST_F(MayPlayExiledWithSourceTest, ACardExiledFaceDownIsPlayableByTheHolderAndOnlyListedToThem)
{
    startGame();
    const int me = players[0]->getPlayerId();
    Server_Card *hidden = put(players[1], "Test Costly Nonland", ZoneNames::EXILE);
    Server_Card *shown = put(players[1], "Test Cheap Nonland", ZoneNames::EXILE);
    hidden->setFaceDown(true);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Peek", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_EQ(namesGranted(me), (QStringList{"Test Cheap Nonland", "Test Costly Nonland"}));
    EXPECT_TRUE(permissions(players[1]->getPlayerId()).isEmpty()); // the owner is offered nothing
    bool listedHidden = false;
    for (const serverrules::PlayPermission &p : permissions(me)) {
        listedHidden = listedHidden || (p.cardId == hidden->getId() && p.zone == ZoneNames::EXILE);
    }
    EXPECT_TRUE(listedHidden);
    Q_UNUSED(shown);
}

TEST_F(MayPlayExiledWithSourceTest, ACardFaceDownInAnotherZoneIsStillNotOffered)
{
    startGame();
    const int me = players[0]->getPlayerId();
    Server_Card *hidden = put(players[0], "Test Cheap Nonland", ZoneNames::GRAVE);
    hidden->setFaceDown(true);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Wills", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(namesGranted(me), QStringList{"Test Wills"});
}
