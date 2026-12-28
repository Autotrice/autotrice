/** @file train_t8_536_amplify_reveal_from_hand_enter_prompt_test.cpp
 *  @brief t8-536: Amplify expands into a Reveal enter prompt: reveal creature-type-sharing cards from hand,
 *         a +1/+1 counter each, one undo. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

extern RNG_Abstract *rng; // provided by movecard_rng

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_PromptRequest::ext)) {
                prompts.append(event.GetExtension(Event_PromptRequest::ext).prompt());
            }
        }
    }
    QList<ServerInfo_Prompt> prompts; ///< the questions this player's client was sent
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
    {"beast", "Name:Test Beast\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\n"},
    {"soldier", "Name:Test Soldier\nManaCost:1 W\nTypes:Creature Soldier\nPT:1/1\n"},
    {"shifter", "Name:Test Shifter\nManaCost:1\nTypes:Creature Shapeshifter\nPT:1/1\nK:Changeling\n"},
    {"crawler", "Name:Test Crawler\nManaCost:3 G\nTypes:Creature Beast\nPT:2/2\nK:Amplify:1\n"},
    {"hydra", "Name:Test Hydra\nManaCost:3 G\nTypes:Creature Beast\nPT:2/2\nK:Amplify:2\n"},
    {"dragon", "Name:Test Dragon\nManaCost:3 G\nTypes:Creature Dragon\nPT:2/2\nK:Devour:1\n"},
    {"twice", "Name:Test Twice\nManaCost:3 G\nTypes:Creature Beast\nPT:2/2\nK:Amplify:1\nK:Amplify:2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Beast", "Test Beast", "Test Soldier", "Test Shifter", "Test Crawler", "Test Crawler",
                             "Test Hydra", "Test Dragon", "Test Twice"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Soldier", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AmplifyTest : public ::testing::Test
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
        startGame();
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

    std::unique_ptr<GameEventStorage> last; ///< the events of the last send()

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        last = std::make_unique<GameEventStorage>();
        return player->processGameCommand(command, rc, *last);
    }

    /// The notices of type @p type among the events of the last send().
    QList<Event_GameLogNotice> noticesOf(Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> out;
        if (!last) {
            return out;
        }
        for (const auto *item : last->getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                out.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
        return out;
    }

    /// A command that changes nothing on the board, so any notices in it come from the SBA pass.
    void say(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_GameSay::ext)->set_message("hi");
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Like put(), but without a command, so the server does no SBA pass until the next command.
    Server_Card *putQuiet(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, zone(player, ZoneNames::TABLE), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }

    void setPt(Server_Player *player, Server_Card *card, const char *value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPT);
        cmd->set_attr_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE);
    }

    void attach(Server_Player *owner, Server_Card *aura, Server_Card *target)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    /// Sets a named counter with a client's Command_SetCardCounter, so the server recomputes P/T afterwards.
    void counter(Server_Player *player, Server_Card *card, const char *type, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_type(type);
        cmd->set_counter_value(value);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    QList<SbaFinding> sbas()
    {
        return computeAdvisorySbas(game, server.library);
    }

    QList<SbaFinding> sbasOfKind(SbaFinding::Kind kind)
    {
        QList<SbaFinding> out;
        for (const SbaFinding &finding : sbas()) {
            if (finding.kind == kind) {
                out.append(finding);
            }
        }
        return out;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }
};

int p1p1(const Server_Card *card)
{
    return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("+1/+1")));
}

/// Moves the first card called @p name from the library to the hand.
Server_Card *toHand(Server_Player *player, const QString &name)
{
    const QList<Server_Card *> deck = player->getZones().value(ZoneNames::DECK)->getCards();
    for (int i = 0; i < deck.size(); ++i) {
        if (deck[i]->getName() == name) {
            const QList<Server_Card *> before = player->getZones().value(ZoneNames::HAND)->getCards();
            CardToMove cardMove;
            cardMove.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::DECK), {&cardMove},
                                       player->getZones().value(ZoneNames::HAND), 0, 0),
                      Response::RespOk);
            for (Server_Card *moved : player->getZones().value(ZoneNames::HAND)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
    }
    return nullptr;
}

TEST_F(AmplifyTest, RevealingBothBeastsGivesTwoCountersAndOneUndoTakesThemBack)
{
    toHand(players[0], "Test Beast");
    toHand(players[0], "Test Beast");
    toHand(players[0], "Test Soldier");
    Server_Card *crawler = put(players[0], "Test Crawler");
    ASSERT_NE(crawler, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->enterDevour);
    EXPECT_EQ(pending->spec.min, 0);
    EXPECT_EQ(pending->spec.options.size(), 2); // the two Beasts, not the Soldier
    ASSERT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(crawler), 2);
    EXPECT_EQ(crawler->getPT(), QString("4/4"));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 3); // revealed, not moved
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(p1p1(crawler), 0);
    EXPECT_FALSE(game->hasResolveHistory()); // one record, one undo
}

/// #3117: how many cards in the hand share a type is hidden: only the player who reveals them is told.
TEST_F(AmplifyTest, TheOtherPlayerIsNotToldHowManyCardsCouldBeRevealed)
{
    toHand(players[0], "Test Beast");
    toHand(players[0], "Test Beast");
    ASSERT_NE(put(players[0], "Test Crawler"), nullptr);
    last->sendToGame(game);
    ASSERT_EQ(uis[0]->prompts.size(), 1);
    EXPECT_EQ(uis[0]->prompts[0].max(), 2u);
    EXPECT_EQ(uis[0]->prompts[0].total(), 2u);
    EXPECT_EQ(uis[0]->prompts[0].options_size(), 2);
    ASSERT_EQ(uis[1]->prompts.size(), 1);
    const ServerInfo_Prompt &seen = uis[1]->prompts[0];
    EXPECT_FALSE(seen.has_min());
    EXPECT_FALSE(seen.has_max());
    EXPECT_FALSE(seen.has_total());
    EXPECT_EQ(seen.options_size(), 0);
    EXPECT_EQ(seen.source_card_name(), "Test Crawler"); // it is on the battlefield
}

/// Devour asks about permanents, which everyone can count.
TEST_F(AmplifyTest, DevourStillTellsTheOtherPlayerHowManyPermanentsThereAre)
{
    ASSERT_NE(put(players[0], "Test Beast"), nullptr);
    ASSERT_NE(put(players[0], "Test Dragon"), nullptr);
    last->sendToGame(game);
    ASSERT_EQ(uis[1]->prompts.size(), 1);
    EXPECT_EQ(uis[1]->prompts[0].max(), 1u);
    EXPECT_EQ(uis[1]->prompts[0].total(), 1u);
}

TEST_F(AmplifyTest, PickingNoneGivesNoCounters)
{
    toHand(players[0], "Test Beast");
    Server_Card *crawler = put(players[0], "Test Crawler");
    ASSERT_NE(crawler, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(crawler), 0);
}

TEST_F(AmplifyTest, AmplifyTwoGivesTwoCountersPerCardAndAChangelingCounts)
{
    toHand(players[0], "Test Beast");
    toHand(players[0], "Test Shifter");
    toHand(players[0], "Test Soldier");
    Server_Card *hydra = put(players[0], "Test Hydra");
    ASSERT_NE(hydra, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2); // Beast and the changeling
    ASSERT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    EXPECT_EQ(p1p1(hydra), 4);
}

TEST_F(AmplifyTest, NothingSharingATypeAsksNothing)
{
    toHand(players[0], "Test Soldier");
    Server_Card *crawler = put(players[0], "Test Crawler");
    ASSERT_NE(crawler, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(crawler), 0);
}

TEST_F(AmplifyTest, TwoAmplifyKeywordsAreNotAutomated)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[6][1]));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    EXPECT_FALSE(script.faces[0].svars.contains(QStringLiteral("AmplifyReveal")));
    bool refused = false;
    for (const rules::KeywordSupport &line : support.keywordLines) {
        refused = refused || !line.reasons.isEmpty();
    }
    EXPECT_TRUE(refused);
}

TEST(AmplifyExpansion, OneAmplifyIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[3][1]));
    EXPECT_TRUE(script.faces[0].svars.contains(QStringLiteral("AmplifyReveal")));
    for (const rules::KeywordSupport &line : rules::checkSupport(script.faces[0]).keywordLines) {
        EXPECT_TRUE(line.reasons.isEmpty());
    }
}

} // namespace
