/** @file play_targeted_veto_test.cpp
 *  @brief PLAY-TARGETED veto: a Play with ValidTgts$ and TgtZone$ Graveyard|Exile no longer carries
 *         `param:Play.nothing-remembered`, and casts the arrowed card from own and opponent graveyards.
 *         Made-up cards only; other Play forms keep the veto.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <vector>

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
    {"three_drop", "Name:Test Three Drop\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"own_replay", "Name:Test Own Replay\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ Play | ValidTgts$ Instant.YouOwn,Sorcery.YouOwn | TgtZone$ Graveyard | ValidSA$ Spell | "
                   "WithoutManaCost$ True | Optional$ True | ReplaceGraveyard$ Exile\n"},
    {"opp_replay", "Name:Test Opp Replay\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ Play | ValidTgts$ Instant.OppOwn,Sorcery.OppOwn | TgtZone$ Graveyard | ValidSA$ Spell | "
                   "WithoutManaCost$ True | Optional$ True | ReplaceGraveyard$ Exile\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Own Replay", "Test Opp Replay", "Test Three Drop", "Test Three Drop"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest promptRequestOf(const GameEventStorage &ges)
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

class PlayTargetedVetoTest : public ::testing::Test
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

    void startGame(bool automate)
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
                          .automateCardEffects = automate};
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
    }

    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        for (const char *fromName : {ZoneNames::DECK, ZoneNames::HAND}) {
            Server_CardZone *from = player->getZones().value(fromName);
            Server_CardZone *dest = player->getZones().value(destZoneName);
            if (from == dest) {
                continue;
            }
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, from, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                    return dest->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void drawArrow(Server_Player *caster,
                          const Server_Card *from,
                          Server_Player *targetPlayer,
                          const Server_Card *targetCard,
                          const char *targetZone = ZoneNames::TABLE)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(targetZone);
        cmd.set_target_card_id(targetCard->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return caster->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answerPrompt(Server_Player *responder, int promptId, unsigned optionIndex, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(optionIndex);
        ResponseContainer rc(0);
        return responder->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *caster)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdUndoResolve(cmd, rc, ges);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *c : player->getZones().value(zoneName)->getCards()) {
            if (c->getName() == name) {
                return true;
            }
        }
        return false;
    }
};

std::vector<QString> reasonsOf(const char *line)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Test Probe\nManaCost:U\nTypes:Sorcery\n") +
                                 QString::fromLatin1(line) + QStringLiteral("\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    std::vector<QString> out;
    for (const rules::AbilitySupport &a : support.abilities) {
        for (const QString &r : a.reasons) {
            out.push_back(r);
        }
    }
    return out;
}

bool hasReason(const char *line, const char *reason)
{
    const auto reasons = reasonsOf(line);
    return std::find(reasons.begin(), reasons.end(), QString::fromLatin1(reason)) != reasons.end();
}

} // namespace

TEST(PlayTargetedVetoSupport, TargetedGraveyardAndExileParseSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Test Heist\nManaCost:U\nTypes:Sorcery\nA:SP$ Play | ValidTgts$ Instant.OppOwn,Sorcery.OppOwn "
        "| TgtZone$ Graveyard | ValidSA$ Spell | WithoutManaCost$ True | Optional$ True | "
        "ReplaceGraveyard$ Exile\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities.first().supported) << support.abilities.first().reasons.join(',').toStdString();
    EXPECT_FALSE(
        hasReason("A:SP$ Play | ValidTgts$ Card | TgtZone$ Exile | ValidSA$ Spell", "param:Play.nothing-remembered"));
}

TEST(PlayTargetedVetoSupport, UnhandledFormsStayManual)
{
    // No ValidTgts: still needs a remembered card.
    EXPECT_TRUE(hasReason("A:SP$ Play | Defined$ Remembered | WithoutManaCost$ True", "param:Play.nothing-remembered"));
    // Hand targets are not handled.
    EXPECT_TRUE(
        hasReason("A:SP$ Play | ValidTgts$ Card | TgtZone$ Hand | ValidSA$ Spell", "param:Play.nothing-remembered"));
    // A Defined$ that still reads a remembered card keeps the veto next to ValidTgts$.
    EXPECT_TRUE(hasReason("A:SP$ Play | ValidTgts$ Card | TgtZone$ Graveyard | Defined$ Remembered | ValidSA$ Spell",
                          "param:Play.nothing-remembered"));
    // A copy of a targeted card is not handled.
    EXPECT_TRUE(hasReason("A:SP$ Play | ValidTgts$ Card | TgtZone$ Graveyard | CopyCard$ True | WithoutManaCost$ True",
                          "param:Play.nothing-remembered"));
}

TEST_F(PlayTargetedVetoTest, CastsTheTargetedCardFromOwnGraveyard)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *replay = moveFromDeck(me, "Test Own Replay", ZoneNames::STACK);
    Server_Card *victim = moveFromDeck(me, "Test Three Drop", ZoneNames::GRAVE);
    ASSERT_NE(replay, nullptr);
    ASSERT_NE(victim, nullptr);
    drawArrow(me, replay, me, victim, ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, replay, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_FALSE(inZone(me, ZoneNames::GRAVE, "Test Three Drop"));
}

TEST_F(PlayTargetedVetoTest, CastsTheTargetedCardFromOpponentGraveyard)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Player *opponent = players[1];
    Server_Card *replay = moveFromDeck(me, "Test Opp Replay", ZoneNames::STACK);
    Server_Card *victim = moveFromDeck(opponent, "Test Three Drop", ZoneNames::GRAVE);
    ASSERT_NE(replay, nullptr);
    ASSERT_NE(victim, nullptr);
    drawArrow(me, replay, opponent, victim, ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, replay, ges), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_FALSE(inZone(opponent, ZoneNames::GRAVE, "Test Three Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(opponent, ZoneNames::GRAVE, "Test Three Drop"));
}
