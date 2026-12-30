/** @file effect_etb_test.cpp
 *  @brief ETB: cards and tokens a resolving effect puts onto the battlefield get their enters replacements (tapped,
 *         counters) and offer enters triggers, as a card put there by hand does.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"warden", "Name:Test Warden\nManaCost:W\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other | "
               "TriggerZones$ Battlefield | Execute$ TrigGain\nSVar:TrigGain:DB$ GainLife | Defined$ You | "
               "LifeAmount$ 1\n"},
    {"sloth", "Name:Test Sloth\nManaCost:G\nTypes:Creature Sloth\nPT:1/1\nK:etbCounter:P1P1:2\n"
              "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ETBTapped | "
              "ReplacementResult$ Updated\nSVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True\n"},
    {"rally", "Name:Test Rally\nManaCost:W\nTypes:Sorcery\n"
              "A:SP$ ChangeZoneAll | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature.YouOwn\n"},
    {"brood", "Name:Test Brood\nManaCost:G\nTypes:Sorcery\n"
              "A:SP$ Token | TokenScript$ test_egg | TokenOwner$ You\n"},
    // Panharmonicon-style doublers: one per covered cause / mode / condition.
    {"panha", "Name:Test Panha\nManaCost:4\nTypes:Artifact\n"
              "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
              "ValidCause$ Creature | Destination$ Battlefield | Description$ doubles creature ETBs\n"},
    {"panha_land", "Name:Test Panha Land\nManaCost:4\nTypes:Artifact\n"
                   "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
                   "ValidCause$ Land | Destination$ Battlefield | Description$ doubles land ETBs\n"},
    {"etb_land", "Name:Test Etb Land\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | "
                 "TriggerZones$ Battlefield | Execute$ TrigNoop\nSVar:TrigNoop:DB$ Cleanup | ClearRemembered$ True\n"},
    {"life_watch", "Name:Test Life Watch\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ LifeGained | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigNoop\n"
                   "SVar:TrigNoop:DB$ Cleanup | ClearRemembered$ True\n"},
    {"panha_life_you",
     "Name:Test Panha Life You\nManaCost:4\nTypes:Artifact\n"
     "S:Mode$ Panharmonicon | ValidMode$ LifeGained | ValidPlayer$ You | ValidCard$ Permanent.YouCtrl | "
     "Description$ doubles my life gain triggers\n"},
    {"panha_life_opp",
     "Name:Test Panha Life Opp\nManaCost:4\nTypes:Artifact\n"
     "S:Mode$ Panharmonicon | ValidMode$ LifeGained | ValidPlayer$ Opponent | ValidCard$ Permanent.YouCtrl | "
     "Description$ doubles opposing life gain triggers\n"},
    {"spell_watch", "Name:Test Spell Watch\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigNoop\n"
                    "SVar:TrigNoop:DB$ Cleanup | ClearRemembered$ True\n"},
    {"panha_spell",
     "Name:Test Panha Spell\nManaCost:4\nTypes:Artifact\n"
     "S:Mode$ Panharmonicon | ValidMode$ SpellCast | ValidCause$ Instant,Sorcery | ValidActivator$ You | "
     "ValidCard$ Permanent.YouCtrl | Description$ doubles my instant and sorcery casts\n"},
    {"counter_watch", "Name:Test Counter Watch\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ CounterAddedOnce | ValidCard$ Permanent.YouCtrl | TriggerZones$ Battlefield | "
                      "Execute$ TrigNoop\nSVar:TrigNoop:DB$ Cleanup | ClearRemembered$ True\n"},
    {"panha_counter", "Name:Test Panha Counter\nManaCost:4\nTypes:Artifact\n"
                      "S:Mode$ Panharmonicon | ValidMode$ CounterAdded,CounterAddedOnce | ValidCard$ "
                      "Permanent.YouCtrl | Description$ doubles counter triggers\n"},
    {"sac_watch", "Name:Test Sac Watch\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ Sacrificed | ValidCard$ Creature | TriggerZones$ Battlefield | Execute$ TrigNoop\n"
                  "SVar:TrigNoop:DB$ Cleanup | ClearRemembered$ True\n"},
    {"panha_sac", "Name:Test Panha Sac\nManaCost:4\nTypes:Artifact\n"
                  "S:Mode$ Panharmonicon | ValidMode$ Sacrificed | ValidCard$ Permanent.YouCtrl | "
                  "Description$ doubles sacrifice triggers\n"},
    {"edict", "Name:Test Edict\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Sacrifice | Defined$ You | SacValid$ Creature\n"},
    {"discard_watch", "Name:Test Discard Watch\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ Discarded | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigNoop\n"
                      "SVar:TrigNoop:DB$ Cleanup | ClearRemembered$ True\n"},
    {"panha_discard", "Name:Test Panha Discard\nManaCost:4\nTypes:Artifact\n"
                      "S:Mode$ Panharmonicon | ValidMode$ Discarded | ValidCard$ Permanent.YouCtrl | "
                      "Description$ doubles discard triggers\n"},
    {"churner", "Name:Test Churner\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | DiscardValid$ Card.Creature\n"},
    {"panha_gated", "Name:Test Panha Gated\nManaCost:4\nTypes:Artifact\n"
                    "S:Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Permanent.YouCtrl | "
                    "ValidCause$ Land | Destination$ Battlefield | IsPresent$ Creature.YouCtrl | "
                    "PresentCompare$ GE2 | Description$ doubles while you control two creatures\n"},
    // R6a: a Panharmonicon static another permanent grants to a creature.
    {"panha_donor", "Name:Test Panha Donor\nManaCost:4\nTypes:Artifact\n"
                    "S:Mode$ Continuous | Affected$ Human.YouCtrl | AddStaticAbility$ GrantedPanha\n"
                    "SVar:GrantedPanha:Mode$ Panharmonicon | ValidMode$ ChangesZone | ValidCard$ Permanent.YouCtrl | "
                    "ValidCause$ Creature | Destination$ Battlefield\n"},
};

const char *kNames[] = {"Test Bear",        "Test Warden",         "Test Sloth",          "Test Rally",
                        "Test Brood",       "Test Panha",          "Test Panha Land",     "Test Etb Land",
                        "Test Life Watch",  "Test Panha Life You", "Test Panha Life Opp", "Test Spell Watch",
                        "Test Panha Spell", "Test Counter Watch",  "Test Panha Counter",  "Test Sac Watch",
                        "Test Panha Sac",   "Test Edict",          "Test Discard Watch",  "Test Panha Discard",
                        "Test Churner",     "Test Panha Gated",    "Test Panha Donor"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : kNames) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectEtbTest : public ::testing::Test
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
        server.library.addTokenScript("test_egg",
                                      "Name:Egg Token\nManaCost:no cost\nTypes:Creature Egg\nColors:green\nPT:0/0\n"
                                      "K:etbCounter:P1P1:1\n");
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
                          .startingLifeTotal = 20,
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to outside any command (offers nothing).
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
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

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    /// Draws @p name into @p player's hand and casts it by moving it to the stack.
    Response::ResponseCode cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK) : Response::RespNameNotFound;
    }

    /// A client's Command_ResolveCard of @p card, through the command handler that offers triggers.
    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode activate(Server_Player *player, const Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// A client's Command_IncCounter on the life counter (counter 0).
    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// G1a: identical offers from one event share a token; this counts the triggers they stand for.
    static int offerCount(Server_Player *player)
    {
        int count = 0;
        for (Server_Card *card : offers(player)) {
            count += card->getOfferCount();
        }
        return count;
    }

    static QList<Server_Card *> tokensNamed(Server_Player *player, const QString &name)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getDestroyOnZoneChange() && card->getName() == name) {
                result.append(card);
            }
        }
        return result;
    }

    static constexpr int kDeclareAttackers = 5;
};

int counters(const Server_Card *card)
{
    int total = 0;
    for (int value : card->getCounters()) {
        total += value;
    }
    return total;
}

TEST_F(EffectEtbTest, ReturnedCardsEnterTappedWithCountersAndOfferTriggers)
{
    startGame();
    place(players[0], "Test Warden", ZoneNames::TABLE);
    ASSERT_NE(place(players[0], "Test Sloth", ZoneNames::GRAVE), nullptr);
    ASSERT_EQ(cast(players[0], "Test Rally"), Response::RespOk);
    ASSERT_EQ(resolve(players[0], stackTop(players[0])), Response::RespOk);
    Server_Card *sloth = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Sloth") {
            sloth = card;
        }
    }
    ASSERT_NE(sloth, nullptr);
    EXPECT_TRUE(sloth->getTapped());
    EXPECT_EQ(counters(sloth), 2);
    EXPECT_EQ(offers(players[0]).size(), 1) << "Test Warden, for the returned Sloth";
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(EffectEtbTest, CreatedTokensGetTheirEnterCounters)
{
    startGame();
    ASSERT_EQ(cast(players[0], "Test Brood"), Response::RespOk);
    ASSERT_EQ(resolve(players[0], stackTop(players[0])), Response::RespOk);
    QList<Server_Card *> eggs = tokensNamed(players[0], "Egg Token") + tokensNamed(players[0], "Egg");
    ASSERT_EQ(eggs.size(), 1);
    EXPECT_EQ(counters(eggs.first()), 1);
}

TEST_F(EffectEtbTest, AutomationOffAppliesNothing)
{
    startGame(false);
    place(players[0], "Test Warden", ZoneNames::TABLE);
    Server_Card *sloth = place(players[0], "Test Sloth", ZoneNames::HAND);
    ASSERT_NE(sloth, nullptr);
    ASSERT_EQ(moveCmd(players[0], sloth, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(EffectEtbTest, PanharmoniconDoublesAndTriplesEnterTriggers)
{
    startGame();
    place(players[0], "Test Warden", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    int before = offerCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]) - before, 1) << "no doubler: the Warden's trigger is single";

    place(players[0], "Test Panha", ZoneNames::TABLE);
    bear = place(players[0], "Test Bear", ZoneNames::HAND);
    before = offerCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]) - before, 2) << "one Panharmonicon doubles it";

    place(players[0], "Test Panha", ZoneNames::TABLE);
    bear = place(players[0], "Test Bear", ZoneNames::HAND);
    before = offerCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]) - before, 3) << "two Panharmonicons double it twice";
}

TEST_F(EffectEtbTest, AGrantedPanharmoniconDoublesTheReceiversTriggers)
{
    startGame();
    Server_Card *warden = place(players[0], "Test Warden", ZoneNames::TABLE);
    place(players[0], "Test Panha Donor", ZoneNames::TABLE);
    const StaticGrants grants(game, server.library, false, false, false, true);
    EXPECT_EQ(grants.of(warden).size(), 1);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    const int before = offerCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]) - before, 2) << "the granted doubler covers the Warden's trigger";
}

TEST_F(EffectEtbTest, PanharmoniconValidCauseExcludesOtherEnteringCards)
{
    startGame();
    place(players[0], "Test Etb Land", ZoneNames::TABLE);
    place(players[0], "Test Panha", ZoneNames::TABLE); // creature causes only
    Server_Card *forest = place(players[0], "Forest", ZoneNames::HAND);
    int before = offerCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], forest, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]) - before, 1) << "a land entering is not a creature cause";

    place(players[0], "Test Panha Land", ZoneNames::TABLE);
    forest = place(players[0], "Forest", ZoneNames::HAND);
    before = offerCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], forest, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]) - before, 2) << "the land doubler covers it";
}

TEST_F(EffectEtbTest, PanharmoniconLifeGainedJudgesValidModeAndValidPlayer)
{
    startGame();
    place(players[0], "Test Life Watch", ZoneNames::TABLE);
    place(players[0], "Test Panha Life Opp", ZoneNames::TABLE);
    ASSERT_EQ(lifeCmd(players[0], 2), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1) << "the opponent-only life doubler does not cover my gain";

    place(players[0], "Test Panha Life You", ZoneNames::TABLE);
    ASSERT_EQ(lifeCmd(players[0], 2), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1 + 2) << "my doubler adds one more offer";
}

TEST_F(EffectEtbTest, PanharmoniconSpellCastJudgesValidCauseAndActivator)
{
    startGame();
    place(players[0], "Test Spell Watch", ZoneNames::TABLE);
    place(players[0], "Test Panha Spell", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Test Bear"), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1) << "a creature spell is not an instant or sorcery";
    ASSERT_EQ(cast(players[0], "Test Brood"), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1 + 2) << "a sorcery is doubled";
}

TEST_F(EffectEtbTest, PanharmoniconCounterTriggerIsDoubled)
{
    startGame();
    place(players[0], "Test Counter Watch", ZoneNames::TABLE);
    place(players[0], "Test Panha Counter", ZoneNames::TABLE);
    Server_Card *sloth = place(players[0], "Test Sloth", ZoneNames::HAND);
    ASSERT_NE(sloth, nullptr);
    ASSERT_EQ(moveCmd(players[0], sloth, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2) << "the counters put on entering offer their trigger twice";
}

TEST_F(EffectEtbTest, PanharmoniconSacrificeTriggerIsDoubled)
{
    startGame();
    place(players[0], "Test Sac Watch", ZoneNames::TABLE);
    place(players[0], "Test Panha Sac", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE); // the only creature: no sacrifice question
    Server_Card *edict = place(players[0], "Test Edict", ZoneNames::STACK);
    ASSERT_NE(edict, nullptr);
    ASSERT_EQ(resolve(players[0], edict), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2);
}

TEST_F(EffectEtbTest, PanharmoniconDiscardTriggerIsDoubled)
{
    startGame();
    place(players[0], "Test Discard Watch", ZoneNames::TABLE);
    place(players[0], "Test Panha Discard", ZoneNames::TABLE);
    // Empty the hand, then hold exactly one creature so the discard needs no question.
    while (!zone(players[0], ZoneNames::HAND)->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
    place(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *churner = place(players[0], "Test Churner", ZoneNames::STACK);
    ASSERT_NE(churner, nullptr);
    ASSERT_EQ(resolve(players[0], churner), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2)
        << "the discarded creature and the resolved discard spell";
    EXPECT_EQ(offerCount(players[0]), 2);
}

TEST_F(EffectEtbTest, PanharmoniconStaticConditionGateIsMeasured)
{
    startGame();
    place(players[0], "Test Etb Land", ZoneNames::TABLE);
    place(players[0], "Test Panha Gated", ZoneNames::TABLE);
    Server_Card *forest = place(players[0], "Forest", ZoneNames::HAND);
    int before = offerCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], forest, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]) - before, 1) << "fewer than two creatures: the gate is closed";

    place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    forest = place(players[0], "Forest", ZoneNames::HAND);
    before = offerCount(players[0]);
    ASSERT_EQ(moveCmd(players[0], forest, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]) - before, 2) << "two creatures: the gate holds and the trigger doubles";
}

TEST_F(EffectEtbTest, PanharmoniconOffersAreUndoneWithTheResolve)
{
    startGame();
    place(players[0], "Test Panha", ZoneNames::TABLE);
    place(players[0], "Test Warden", ZoneNames::TABLE);
    ASSERT_EQ(cast(players[0], "Test Brood"), Response::RespOk);
    ASSERT_EQ(resolve(players[0], stackTop(players[0])), Response::RespOk);
    ASSERT_EQ(offerCount(players[0]), 2) << "the token entering is doubled";
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
}

} // namespace
