/** @file t8_952_changezone_sideboard_or_exile_pick_to_hand_test.cpp
 *  @brief `Origin$ Sideboard,Exile` pick to the hand (Karn, the Great Creator -2): the caster picks one artifact they
 * own from outside the game or from face-up exile, or none; it goes to their hand.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_move_card_struct.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code links against one shared RNG handle (the deck is shuffled when the game starts).
RNG_Abstract *rng = nullptr;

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"siderock", "Name:Test Side Rock\nManaCost:1\nTypes:Artifact\n"},
    {"wish", "Name:Test Wish\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Sideboard,Exile | Destination$ Hand | ChangeType$ Artifact.YouOwn | "
             "ChangeTypeDesc$ artifact they own | ChangeNum$ 1 | Hidden$ True | Reveal$ True\n"},
    {"deathwish", "Name:Test Death Wish\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Sideboard,Exile | Destination$ Hand | ChangeType$ Artifact.YouOwn | "
                  "ChangeTypeDesc$ artifact they own | ChangeNum$ 1 | Hidden$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Wish", "main");
    deck.addCard("Test Death Wish", "main");
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Rock", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Test Side Rock", "side");
    deck.addCard("Test Bear", "side");
    return deck.writeToString_Native().toStdString();
}

class WishTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    /// Moves the first card called @p name from hand or library to exile, face down when @p down.
    static Server_Card *exile(Server_Player *player, const QString &name, bool down)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                move.set_face_down(down);
                GameEventStorage ges;
                EXPECT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::EXILE), 0, 0),
                    Response::RespOk);
                return zone(player, ZoneNames::EXILE)->getCards().last();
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
};

int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

/// The option whose label is @p label, or -1.
int optionIndex(const PromptSpec &spec, const QString &label)
{
    for (int i = 0; i < spec.options.size(); ++i) {
        if (spec.options[i].label == label) {
            return i;
        }
    }
    return -1;
}

const QString kKarn =
    "Name:Test Karn\nManaCost:4\nTypes:Legendary Planeswalker Karn\nLoyalty:5\n"
    "A:AB$ ChangeZone | Cost$ SubCounter<2/LOYALTY> | Planeswalker$ True | Origin$ Sideboard,Exile | Destination$ Hand "
    "| "
    "ChangeType$ Artifact.YouOwn | ChangeTypeDesc$ artifact they own | ChangeNum$ 1 | Hidden$ True | Reveal$ True\n";

rules::FaceSupport supportOf(const QString &script)
{
    return rules::checkSupport(rules::CardScript::parse(script).faces[0]);
}

TEST(SideboardOrExilePickSupport, KarnIsSupportedAndCarriesNoOriginReason)
{
    const rules::FaceSupport s = supportOf(kKarn);
    for (const auto &ability : s.abilities) {
        for (const QString &reason : ability.reasons) {
            EXPECT_FALSE(reason.startsWith(QStringLiteral("zone:ChangeZone.Origin"))) << reason.toStdString();
            EXPECT_NE(reason, QStringLiteral("param:ChangeZone.ChangeType"));
            EXPECT_NE(reason, QStringLiteral("targets:none"));
        }
    }
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_TRUE(s.abilities[0].supported);
}

TEST(SideboardOrExilePickSupport, EitherOrderIsReadAndNearMissesAreNot)
{
    QString swapped = kKarn;
    swapped.replace("Sideboard,Exile", "Exile,Sideboard");
    EXPECT_TRUE(supportOf(swapped).abilities[0].supported);
    QString toGrave = kKarn;
    toGrave.replace("Destination$ Hand", "Destination$ Graveyard");
    EXPECT_FALSE(supportOf(toGrave).abilities[0].supported);
    QString targeted = kKarn;
    targeted.replace("Origin$", "ValidTgts$ Creature | Origin$");
    EXPECT_FALSE(supportOf(targeted).abilities[0].supported);
    QString withHand = kKarn;
    withHand.replace("Sideboard,Exile", "Sideboard,Exile,Hand");
    EXPECT_FALSE(supportOf(withHand).abilities[0].supported);
}

TEST_F(WishTest, OffersTheSideboardAndFaceUpExileArtifactsOnly)
{
    startGame();
    Server_Card *faceUp = exile(players[0], "Test Rock", false);
    Server_Card *faceDown = exile(players[0], "Test Rock", true);
    ASSERT_NE(faceUp, nullptr);
    ASSERT_NE(faceDown, nullptr);
    Server_Card *spell = put(players[0], "Test Wish", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec spec = game->getPendingResolve()->spec;
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    ASSERT_EQ(spec.options.size(), 2) << "the sideboard artifact and the face-up exiled one";
    EXPECT_GE(optionIndex(spec, "Test Side Rock"), 0);
    EXPECT_GE(optionIndex(spec, "Test Rock"), 0);
    EXPECT_EQ(optionIndex(spec, "Test Bear"), -1) << "a non-artifact is not offered";
    EXPECT_EQ(spec.min, 0);
    EXPECT_EQ(spec.max, 1);
}

TEST_F(WishTest, PickingTheSideboardCardPutsItInHandAndUndoRestores)
{
    startGame();
    exile(players[0], "Test Rock", false);
    Server_Card *spell = put(players[0], "Test Wish", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(optionIndex(game->getPendingResolve()->spec, "Test Side Rock"));
    ResponseContainer rc(0);
    GameEventStorage picked;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, picked), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Side Rock"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Side Rock"), 0);
    EXPECT_EQ(inZone(players[0], ZoneNames::EXILE, "Test Rock"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Side Rock"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Side Rock"), 0);
}

TEST_F(WishTest, PickingTheSideboardCardRevealsIt)
{
    startGame();
    exile(players[0], "Test Rock", false);
    const auto pickAndCountReveals = [&](const char *name) -> int {
        Server_Card *spell = put(players[0], "Test Wish", ZoneNames::STACK);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        Command_PromptResponse pick;
        pick.set_prompt_id(game->getPendingResolve()->promptId);
        pick.add_option(optionIndex(game->getPendingResolve()->spec, name));
        ResponseContainer rc(0);
        GameEventStorage picked;
        EXPECT_EQ(players[0]->cmdPromptResponse(pick, rc, picked), Response::RespOk);
        int reveals = 0;
        for (const auto *item : picked.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_RevealCards::ext) &&
                item->getGameEvent().GetExtension(Event_RevealCards::ext).zone_name() == ZoneNames::SIDEBOARD) {
                ++reveals;
            }
        }
        return reveals;
    };
    EXPECT_EQ(pickAndCountReveals("Test Side Rock"), 1) << "CR 701.20: a card from outside the game is revealed";
}

TEST_F(WishTest, APlainSideboardPickWithoutRevealStaysSecret)
{
    startGame();
    exile(players[0], "Test Rock", false);
    Server_Card *spell = put(players[0], "Test Death Wish", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(optionIndex(game->getPendingResolve()->spec, "Test Side Rock"));
    ResponseContainer rc(0);
    GameEventStorage picked;
    EXPECT_EQ(players[0]->cmdPromptResponse(pick, rc, picked), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Side Rock"), 1);
    for (const auto *item : picked.getGameEventList()) {
        EXPECT_FALSE(item->getGameEvent().HasExtension(Event_RevealCards::ext));
    }
}

TEST_F(WishTest, PickingTheExiledCardPutsItInHand)
{
    startGame();
    exile(players[0], "Test Rock", false);
    Server_Card *spell = put(players[0], "Test Wish", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(optionIndex(game->getPendingResolve()->spec, "Test Rock"));
    ResponseContainer rc(0);
    GameEventStorage picked;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, picked), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Rock"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::EXILE, "Test Rock"), 0);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Side Rock"), 1);
}

TEST_F(WishTest, DecliningMovesNothing)
{
    startGame();
    exile(players[0], "Test Rock", false);
    Server_Card *spell = put(players[0], "Test Wish", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    ResponseContainer rc(0);
    GameEventStorage picked;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, picked), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::SIDEBOARD, "Test Side Rock"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::EXILE, "Test Rock"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Side Rock") + inZone(players[0], ZoneNames::HAND, "Test Rock"),
              0);
}

} // namespace
