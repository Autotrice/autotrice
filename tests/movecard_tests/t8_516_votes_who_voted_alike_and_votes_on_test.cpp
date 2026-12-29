/** @file t8_516_votes_who_voted_alike_and_votes_on_test.cpp
 *  @brief T8-516: a vote over cards judges "you" as the effect's controller (not the voter), and reads the zone
 *         `Zone$` names (a graveyard), so Council's Judgment and Custodi Squire play. Scripts are made up.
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

QStringList voteReasons(const QString &vote)
{
    return faceReasons(QStringLiteral("Name:Test Vote\nTypes:Sorcery\nA:SP$ %1\n").arg(vote));
}

// ---- rules side: the card vote's Zone$ ---------------------------------------------------------

TEST(T8_516VoteRules, GraveyardPoolIsSupportedForACardVote)
{
    // Custodi Squire: "an artifact, creature, or enchantment card in your graveyard".
    EXPECT_EQ(voteReasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature.YouOwn,Enchantment.YouOwn,"
                                         "Artifact.YouOwn | Zone$ Graveyard")),
              QStringList{});
    // The battlefield is the default, and naming it changes nothing.
    EXPECT_EQ(voteReasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | Zone$ Battlefield")),
              QStringList{});
}

TEST(T8_516VoteRules, OtherZonesAndAPlayerVoteStayManual)
{
    // Only a graveyard is read beside the battlefield.
    EXPECT_FALSE(voteReasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | Zone$ Hand")).isEmpty());
    // Zone$ is the card vote's pool: a vote over Choices$ SVars does not read it.
    EXPECT_FALSE(voteReasons(QStringLiteral("Vote | Defined$ Player | Choices$ DBA | Zone$ Graveyard\n"
                                           "SVar:DBA:DB$ Draw")).isEmpty());
}

// ---- server side: who "you" is, and where the pool is read ------------------------------------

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
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"gravevote", "Name:Test Grave Vote\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | VoteCard$ "
                  "Creature.YouOwn | Zone$ Graveyard | VoteSubAbility$ DBReturn\nSVar:DBReturn:DB$ ChangeZone | "
                  "Defined$ Remembered | Origin$ Graveyard | Destination$ Hand\n"},
    {"viewpoint", "Name:Test Viewpoint Vote\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | VoteCard$ "
                  "Creature.YouCtrl | VoteSubAbility$ DBExile\nSVar:DBExile:DB$ ChangeZone | Defined$ Remembered | "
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
    for (const char *name : {"Test Grave Vote", "Test Viewpoint Vote"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Elf", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class Vote516Test : public ::testing::Test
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

    /// Every option label a prompt carried, in order.
    static QStringList optionLabels(const Event_PromptRequest &request)
    {
        QStringList labels;
        if (!request.has_prompt()) {
            return labels;
        }
        for (const auto &option : request.prompt().options()) {
            labels.append(QString::fromStdString(option.label()));
        }
        return labels;
    }
};

TEST_F(Vote516Test, GraveyardVotePoolsTheControllersGraveyard)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *theirs = put(players[1], "Test Elf", ZoneNames::GRAVE);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    Server_Card *spell = put(players[0], "Test Grave Vote", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // Both voters vote over the caster's graveyard: YouOwn is read with the caster as "you".
    EXPECT_EQ(optionLabels(requestOf(ges)), QStringList{"Test Bear"});
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the opponent still has to vote";
    EXPECT_EQ(optionLabels(requestOf(a1)), QStringList{"Test Bear"});
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(mine), QString(ZoneNames::HAND)) << "the voted card comes back from the graveyard";
    EXPECT_EQ(zoneOf(theirs), QString(ZoneNames::GRAVE));
}

TEST_F(Vote516Test, YouIsTheEffectControllerForEveryVoter)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Elf");
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    Server_Card *spell = put(players[0], "Test Viewpoint Vote", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(optionLabels(requestOf(ges)), QStringList{"Test Bear"});
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // The opponent votes over the same "you": the caster, not the voter.
    EXPECT_EQ(optionLabels(requestOf(a1)), QStringList{"Test Bear"});
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(mine), QString(ZoneNames::EXILE));
    EXPECT_EQ(zoneOf(theirs), QString(ZoneNames::TABLE));
}

} // namespace
