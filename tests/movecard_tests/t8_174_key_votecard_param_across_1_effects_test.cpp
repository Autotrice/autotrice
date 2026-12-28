/** @file t8_174_key_votecard_param_across_1_effects_test.cpp
 *  @brief T8-174: the `VoteCard$` parameter of Vote: a vote over a ValidSelector card pool instead of Choices$
 *         SVars. Each voter picks one card, judged as that voter sees it, the cards with the most votes are
 *         remembered for VoteSubAbility$, and a tie remembers every tied card. Scripts are made up.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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

using rules::ScriptAbility;

/// Every blocking reason of the first face of @p text, the way the coverage dump collects them.
QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

/// @p vote as the spell link of a made-up sorcery.
QStringList voteReasons(const QString &vote)
{
    return faceReasons(QStringLiteral("Name:Test Vote\nTypes:Sorcery\nA:SP$ %1\n").arg(vote));
}

// ---- rules side: which VoteCard$ forms are automated --------------------------------------------------------

TEST(T8_174VoteCardRules, SelectorPoolIsSupportedWithoutChoices)
{
    // A Vote over cards needs no Choices$: the pool replaces the choice SVars.
    for (const char *form : {"Creature.YouDontCtrl", "Creature.YouOwn,Enchantment.YouOwn,Artifact.YouOwn",
                             "Permanent.nonLand+YouDontCtrl"}) {
        EXPECT_EQ(voteReasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ %1").arg(QLatin1String(form))),
                  QStringList{})
            << form;
    }
}

TEST(T8_174VoteCardRules, WinnersAreRememberedForTheSubAbility)
{
    // The sub-ability reads the winners as `Defined$ Remembered`, so the vote has to be a memory producer.
    EXPECT_EQ(faceReasons(QStringLiteral("Name:Test Judgment\nTypes:Sorcery\n"
                                         "A:SP$ Vote | Defined$ Player | VoteCard$ Permanent.nonLand+YouDontCtrl | "
                                         "VoteSubAbility$ DBExile\n"
                                         "SVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | "
                                         "Destination$ Exile\n")),
              QStringList{});
}

TEST(T8_174VoteCardRules, UnsupportedSelectorPartStaysManual)
{
    EXPECT_FALSE(voteReasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature.notARealProp")).isEmpty());
}

TEST(T8_174VoteCardRules, ZoneAndPerVoteModesStayManual)
{
    // Only a battlefield or graveyard pool is read (t8-516 added the graveyard); other zones stay manual here.
    EXPECT_FALSE(
        voteReasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | Zone$ Hand")).isEmpty());
    // A card vote runs one sub-ability on its winners: the per-vote passes and the inlined counts stay manual.
    EXPECT_FALSE(voteReasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | EachVote$ True")).isEmpty());
    EXPECT_FALSE(
        voteReasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | StoreVoteNum$ True")).isEmpty());
    // Choices$ and VoteCard$ together are not a vote the server runs.
    EXPECT_FALSE(voteReasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | Choices$ DBA")).isEmpty());
}

// ---- server side: the card vote --------------------------------------------------------------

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
    {"elftoken", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"vote", "Name:Test Card Vote\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | VoteCard$ Creature | "
             "VoteSubAbility$ DBExile\nSVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | "
             "Destination$ Exile\n"},
    {"dontctrl", "Name:Test Card Vote Not Mine\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | VoteCard$ "
                 "Creature.YouDontCtrl | VoteSubAbility$ DBExile\nSVar:DBExile:DB$ ChangeZone | Defined$ Remembered | "
                 "Origin$ Battlefield | Destination$ Exile\n"},
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Card Vote", "Test Card Vote Not Mine"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class VoteCardTest : public ::testing::Test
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static QString zoneOf(const Server_Card *card)
    {
        return card && card->getZone() ? card->getZone()->getName() : QString();
    }

    /// Casts @p name from @p player's hand onto the stack.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        return put(player, name, ZoneNames::STACK);
    }

    /// The number of options a prompt carried.
    static int optionCount(const Event_PromptRequest &request)
    {
        return request.has_prompt() ? request.prompt().options_size() : 0;
    }
};

TEST_F(VoteCardTest, WinnerIsExiledAndUndoBringsItBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    Server_Card *spell = cast(players[0], "Test Card Vote");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the opponent still has to vote";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_EQ(zoneOf(mine), QString(ZoneNames::TABLE)) << "nothing runs before every vote is in";
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(mine), QString(ZoneNames::EXILE)) << "the card with both votes is exiled";
    EXPECT_EQ(zoneOf(theirs), QString(ZoneNames::TABLE));
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zoneOf(mine), QString(ZoneNames::TABLE)) << "one undo brings the exile back";
    EXPECT_EQ(zoneOf(theirs), QString(ZoneNames::TABLE));
}

TEST_F(VoteCardTest, TiedWinnersAreAllExiled)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    Server_Card *spell = cast(players[0], "Test Card Vote");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(mine), QString(ZoneNames::EXILE));
    EXPECT_EQ(zoneOf(theirs), QString(ZoneNames::EXILE));
}

TEST_F(VoteCardTest, PoolIsJudgedFromTheEffectControllersViewpoint)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    Server_Card *spell = cast(players[0], "Test Card Vote Not Mine");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // "you" is the caster for every voter: both vote over the creatures the caster doesn't control.
    EXPECT_EQ(optionCount(requestOf(ges)), 1) << "the caster may only vote for the opponent's creature";
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(optionCount(requestOf(a1)), 1) << "the opponent votes over the same pool, not their own creatures";
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    // Both votes went to the same card (the option order is the same for both), so only it is exiled.
    EXPECT_EQ(zoneOf(mine), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(theirs), QString(ZoneNames::EXILE));
}

} // namespace
