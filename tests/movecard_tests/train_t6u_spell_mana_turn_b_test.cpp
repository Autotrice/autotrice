/** @file train_t6u_spell_mana_turn_b_test.cpp
 *  @brief The Play parameter seam: AllowRepeats, ManaConversion, ShowCardToActivator, the raise / reduce cost
 *         modifiers and ReplaceGraveyardValid. Support checks and made-up scripts only.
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

#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

const char *const kScripts[][2] = {
    {"repeat", "Name:Test Repeat\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True | "
               "CopyCard$ True | Amount$ 3 | AllowRepeats$ True\n"},
    {"single_repeat", "Name:Test Single Repeat\nManaCost:U\nTypes:Sorcery\n"
                      "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True | "
                      "CopyCard$ True | Amount$ 3\n"},
    {"replay_instant", "Name:Test Replay Instant\nManaCost:U\nTypes:Sorcery\n"
                       "A:SP$ Play | Valid$ Card.YouOwn+Instant | ValidZone$ Graveyard | ValidSA$ Spell | "
                       "WithoutManaCost$ True | ReplaceGraveyard$ Exile | ReplaceGraveyardValid$ Instant\n"},
    {"replay_artifact", "Name:Test Replay Artifact\nManaCost:U\nTypes:Sorcery\n"
                        "A:SP$ Play | Valid$ Card.YouOwn+Artifact | ValidZone$ Graveyard | ValidSA$ Spell | "
                        "WithoutManaCost$ True | ReplaceGraveyard$ Exile | ReplaceGraveyardValid$ Instant\n"},
    {"shock", "Name:Test Shock\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | NumDmg$ 1 | Defined$ Player.Opponent\n"},
    {"bauble", "Name:Test Bauble\nManaCost:0\nTypes:Artifact\nA:AB$ Draw | NumCards$ 1 | Cost$ T\n"},
    {"target", "Name:Test Target\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Repeat", "Test Single Repeat", "Test Replay Instant", "Test Replay Artifact",
                             "Test Shock", "Test Bauble", "Test Target"}) {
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

QStringList supportReasons(const char *body)
{
    const rules::CardScript script = rules::CardScript::parse(
        QString::fromLatin1("Name:T\nManaCost:U\nTypes:Sorcery\n") + QString::fromLatin1(body));
    return rules::checkSupport(script.faces.first()).abilities.first().reasons;
}

class PlayParamTest : public ::testing::Test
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

    /// Resolves @p card from the stack, answering the first prompt with option 0 when one is asked.
    static void resolveAnsweringFirst(Server_Player *me, Server_Card *card)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolveCard(me, card, ges), Response::RespOk);
        const Event_PromptRequest req = promptRequestOf(ges);
        if (req.has_prompt()) {
            GameEventStorage answerGes;
            ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
        }
    }

    static Server_Card *stackCardNamed(Server_Player *player, const QString &name)
    {
        for (Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int stackCountNamed(Server_Player *player, const QString &name)
    {
        int count = 0;
        for (const Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (c->getName() == name) {
                ++count;
            }
        }
        return count;
    }
};

TEST(PlayParamSupportTest, AllowRepeatsNeedsACopy)
{
    const QString base =
        "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True | Amount$ 3";
    EXPECT_TRUE(supportReasons((base + " | CopyCard$ True | AllowRepeats$ True\n").toLatin1()).isEmpty());
    EXPECT_TRUE(supportReasons((base + " | CopyCard$ True | AllowRepeats$ False\n").toLatin1()).isEmpty());
    EXPECT_FALSE(supportReasons((base + " | AllowRepeats$ True\n").toLatin1()).isEmpty());
    EXPECT_FALSE(supportReasons((base + " | CopyCard$ True | AllowRepeats$ Sometimes\n").toLatin1()).isEmpty());
}

TEST(PlayParamSupportTest, ManaConversionIsReadable)
{
    const QString base = "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True";
    EXPECT_TRUE(supportReasons((base + " | ManaConversion$ AnyType->AnyType\n").toLatin1()).isEmpty());
    EXPECT_TRUE(supportReasons((base + " | ManaConversion$ White->AnyColor\n").toLatin1()).isEmpty());
    EXPECT_FALSE(supportReasons((base + " | ManaConversion$ Nonsense\n").toLatin1()).isEmpty());
}

TEST(PlayParamSupportTest, ShowCardToActivatorIsDisplayOnly)
{
    const QString base = "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True";
    EXPECT_TRUE(supportReasons((base + " | ShowCardToActivator$ True\n").toLatin1()).isEmpty());
    EXPECT_TRUE(supportReasons((base + " | ShowCardToActivator$ False\n").toLatin1()).isEmpty());
    EXPECT_FALSE(supportReasons((base + " | ShowCardToActivator$ Maybe\n").toLatin1()).isEmpty());
}

TEST(PlayParamSupportTest, CostModifiersAreReadable)
{
    const QString base = "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True";
    EXPECT_TRUE(supportReasons((base + " | PlayRaiseCost$ R R\n").toLatin1()).isEmpty());
    EXPECT_TRUE(supportReasons((base + " | PlayRaiseCost$ Sac<1/Creature>\n").toLatin1()).isEmpty());
    EXPECT_FALSE(supportReasons((base + " | PlayRaiseCost$ Mandatory\n").toLatin1()).isEmpty());
    EXPECT_TRUE(supportReasons((base + " | PlayReduceCost$ 2\n").toLatin1()).isEmpty());
    EXPECT_FALSE(supportReasons((base + " | PlayReduceCost$ X\n").toLatin1()).isEmpty());
}

TEST(PlayParamSupportTest, ReplaceGraveyardValidNeedsExileAndAReadableSelector)
{
    const QString base =
        "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Graveyard | ValidSA$ Spell | WithoutManaCost$ True";
    EXPECT_TRUE(
        supportReasons((base + " | ReplaceGraveyard$ Exile | ReplaceGraveyardValid$ Instant\n").toLatin1()).isEmpty());
    EXPECT_FALSE(supportReasons((base + " | ReplaceGraveyardValid$ Instant\n").toLatin1()).isEmpty());
    EXPECT_FALSE(
        supportReasons(
            (base + " | ReplaceGraveyard$ Exile | ReplaceGraveyardValid$ Card.NotedForArcaneSavant\n").toLatin1())
            .isEmpty());
}

TEST_F(PlayParamTest, AllowRepeatsCastsTheSameCopyUpToTheAmount)
{
    startGame();
    Server_Player *me = players[0];
    moveFromDeck(me, "Test Target", ZoneNames::HAND);
    Server_Card *repeat = moveFromDeck(me, "Test Repeat", ZoneNames::STACK);
    ASSERT_NE(repeat, nullptr);
    resolveAnsweringFirst(me, repeat);
    EXPECT_EQ(stackCountNamed(me, "Test Target"), 3);

    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_EQ(stackCountNamed(me, "Test Target"), 0);
}

TEST_F(PlayParamTest, WithoutAllowRepeatsOneCopyIsMade)
{
    startGame();
    Server_Player *me = players[0];
    moveFromDeck(me, "Test Target", ZoneNames::HAND);
    Server_Card *single = moveFromDeck(me, "Test Single Repeat", ZoneNames::STACK);
    ASSERT_NE(single, nullptr);
    resolveAnsweringFirst(me, single);
    EXPECT_EQ(stackCountNamed(me, "Test Target"), 1);
}

TEST_F(PlayParamTest, ReplaceGraveyardValidExilesOnlyTheMatchingType)
{
    startGame();
    Server_Player *me = players[0];
    // The instant matches Instant: it is exiled instead once it leaves the stack.
    moveFromDeck(me, "Test Shock", ZoneNames::GRAVE);
    Server_Card *replayInstant = moveFromDeck(me, "Test Replay Instant", ZoneNames::STACK);
    ASSERT_NE(replayInstant, nullptr);
    resolveAnsweringFirst(me, replayInstant);
    Server_Card *castInstant = stackCardNamed(me, "Test Shock");
    ASSERT_NE(castInstant, nullptr);
    EXPECT_TRUE(castInstant->getExileInsteadOfGrave());

    // The artifact does not match Instant,Sorcery: it graveyards normally.
    moveFromDeck(me, "Test Bauble", ZoneNames::GRAVE);
    Server_Card *replayArtifact = moveFromDeck(me, "Test Replay Artifact", ZoneNames::STACK);
    ASSERT_NE(replayArtifact, nullptr);
    resolveAnsweringFirst(me, replayArtifact);
    Server_Card *castArtifact = stackCardNamed(me, "Test Bauble");
    ASSERT_NE(castArtifact, nullptr);
    EXPECT_FALSE(castArtifact->getExileInsteadOfGrave());
}

} // namespace
