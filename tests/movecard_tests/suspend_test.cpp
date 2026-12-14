/** @file suspend_test.cpp
 *  @brief KW-SUSPEND (CR 702.62): K:Suspend:N:cost expands to a hand ability that exiles the card with N time counters
 *         and an upkeep trigger in exile that removes one; when the last is removed its owner may cast it for free,
 *         and a creature cast that way has haste. Real Forge cards: Rift Bolt, Ancestral Vision, Greater Gargadon.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rules/unless_spec.h>
#include "game/server_mana.h"
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>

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

// The real Forge scripts (forge-gui/res/cardsfolder), copied verbatim.
const char *kScripts[][2] = {
    {"rift_bolt",
     "Name:Rift Bolt\nManaCost:2 R\nTypes:Sorcery\n"
     "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | SpellDescription$ CARDNAME deals 3 damage to any target.\n"
     "K:Suspend:1:R\n"
     "Oracle:Rift Bolt deals 3 damage to any target.\\nSuspend 1—{R} (Rather than cast this card from your hand, you may "
     "pay {R} and exile it with a time counter on it. At the beginning of your upkeep, remove a time counter. When the "
     "last is removed, you may cast it without paying its mana cost.)\n"},
    {"ancestral_vision",
     "Name:Ancestral Vision\nManaCost:no cost\nColors:blue\nTypes:Sorcery\nK:Suspend:4:U\n"
     "A:SP$ Draw | NumCards$ 3 | ValidTgts$ Player | SpellDescription$ Target player draws three cards.\n"
     "Oracle:Suspend 4—{U} (Rather than cast this card from your hand, pay {U} and exile it with four time counters on "
     "it. At the beginning of your upkeep, remove a time counter. When the last is removed, you may cast it without "
     "paying its mana cost.)\\nTarget player draws three cards.\n"},
    {"greater_gargadon",
     "Name:Greater Gargadon\nManaCost:9 R\nTypes:Creature Beast\nPT:9/7\nK:Suspend:10:R\n"
     "A:AB$ RemoveCounter | Cost$ Sac<1/Artifact;Creature;Land/artifact, creature or land> | CostDesc$ Sacrifice an "
     "artifact, creature, or land: | Defined$ Self | CounterType$ TIME | CounterNum$ 1 | ActivationZone$ Exile | "
     "IsPresent$ Card.Self+suspended | PresentZone$ Exile | SpellDescription$ Remove a time counter from CARDNAME. "
     "Activate only if CARDNAME is suspended.\n"
     "Oracle:Suspend 10—{R}\\nSacrifice an artifact, creature, or land: Remove a time counter from Greater Gargadon. "
     "Activate only if Greater Gargadon is suspended.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Rift Bolt", "Ancestral Vision", "Greater Gargadon"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SuspendTest : public ::testing::Test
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
            server.library.addScript(path, QString::fromUtf8(text));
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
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

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from,
                                   const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode stackArrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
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

    /// Puts @p name on the battlefield outside any command.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        return place(player, name, ZoneNames::TABLE);
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Passes the turn round the table back to player 0 and moves to their upkeep.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 2; ++i) {
            ASSERT_EQ(nextTurnCmd(players[game->getActivePlayer()]), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    }

    static int ageOf(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("AGE"));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void floatMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    int pool(Server_Player *player, QChar letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, letter))->getCount();
    }

    /// Answers the pending UnlessPay prompt: option 0 pays, 1 declines.
    void answer(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
        EXPECT_EQ(pending->responderId, player->getPlayerId());
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    void undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }
    /// The index of the suspend hand ability K:Suspend expanded into (the ChangeZone to exile from the hand).
    int suspendIndex(const QString &name)
    {
        const auto lookup = server.library.find(name);
        if (!lookup) {
            return -1;
        }
        const QList<rules::ScriptAbility> &abilities = lookup.script->faces[0].abilities;
        for (int i = 0; i < abilities.size(); ++i) {
            if (abilities[i].api == QLatin1String("ChangeZone") &&
                abilities[i].param(QStringLiteral("ActivationZone")) == QLatin1String("Hand")) {
                return i;
            }
        }
        return -1;
    }

    /// Activates the suspend ability of @p card in player 0's hand with @p mana floating, then resolves it.
    Server_Card *suspend(Server_Card *card, QChar mana)
    {
        floatMana(players[0], mana, 1);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_zone(ZoneNames::HAND);
        cmd->set_ability_index(suspendIndex(card->getName()));
        cmd->set_pay_cost(true);
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        if (stack.isEmpty()) {
            ADD_FAILURE() << "the suspend ability is not on the stack";
            return nullptr;
        }
        EXPECT_EQ(resolveCmd(players[0], stack.last()), Response::RespOk);
        return find(players[0], ZoneNames::EXILE, card->getName());
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int timeOf(const Server_Card *card)
    {
        const int id = card ? card->counterIdForType(QStringLiteral("TIME")) : -1;
        return id >= 0 ? card->getCounter(id) : 0;
    }

    /// The upkeep offer whose source is @p card, or null.
    static Server_Card *offerOf(Server_Player *player, const Server_Card *card)
    {
        for (Server_Card *offer : offers(player)) {
            if (offer->getOfferedTriggerSource() == card) {
                return offer;
            }
        }
        return nullptr;
    }

    /// Answers the pending Confirm prompt: option 0 is yes, 1 is no.
    void confirm(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->spec.kind, PromptSpec::Confirm);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static bool hasHaste(Server_Game *g, const rules::CardScriptLibrary &library, const Server_Card *card)
    {
        return grantedKeywordsOf(g, library, card).keywords.contains(QStringLiteral("Haste"));
    }
};

TEST(SuspendParse, ExpandsToAHandAbilityAndAnUpkeepTriggerInExile)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.abilities.size(), 2);
    const rules::ScriptAbility &hand = face.abilities[1];
    EXPECT_EQ(hand.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(hand.param(QStringLiteral("Cost")), QStringLiteral("R"));
    EXPECT_EQ(hand.param(QStringLiteral("Destination")), QStringLiteral("Exile"));
    EXPECT_EQ(hand.param(QStringLiteral("WithCountersAmount")), QStringLiteral("1"));
    EXPECT_EQ(hand.param(QStringLiteral("SorcerySpeed")), QStringLiteral("True")) << "a sorcery";
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("TriggerZones")), QStringLiteral("Exile"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Phase")), QStringLiteral("Upkeep"));

    const rules::CardScript instant = rules::CardScript::parse(
        QStringLiteral("Name:X\nManaCost:1 U\nTypes:Instant\nK:Suspend:2:U\nA:SP$ Draw | NumCards$ 1\n"));
    EXPECT_FALSE(instant.faces[0].abilities[1].has(QStringLiteral("SorcerySpeed"))) << "an instant suspends any time";
    const rules::CardScript flash = rules::CardScript::parse(
        QStringLiteral("Name:Y\nManaCost:1 U\nTypes:Creature\nPT:1/1\nK:Flash\nK:Suspend:2:U\n"));
    EXPECT_FALSE(flash.faces[0].abilities[0].has(QStringLiteral("SorcerySpeed"))) << "so does a card with flash";

    const rules::CardScript xCard = rules::CardScript::parse(
        QStringLiteral("Name:Z\nManaCost:X R\nTypes:Sorcery\nK:Suspend:X:X R\nA:SP$ Draw | NumCards$ 1\n"));
    EXPECT_EQ(xCard.faces[0].abilities.size(), 1) << "Suspend X is not expanded";
    EXPECT_TRUE(xCard.faces[0].triggers.isEmpty());
    const rules::FaceSupport xSupport = rules::checkSupport(xCard.faces[0]);
    ASSERT_EQ(xSupport.keywordLines.size(), 1);
    EXPECT_TRUE(xSupport.keywordLines[0].reasons.contains(QStringLiteral("keyword:Suspend.shape")));
}

TEST(SuspendParse, TheRealCardsAreSupported)
{
    for (int i = 0; i < 3; ++i) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[i][1]));
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        for (const auto &line : support.keywordLines) {
            EXPECT_TRUE(line.parsed) << kScripts[i][0];
            EXPECT_TRUE(line.reasons.isEmpty()) << kScripts[i][0] << ": " << line.reasons.join(",").toStdString();
        }
        for (const rules::AbilitySupport &ability : support.abilities) {
            if (ability.source.startsWith(QStringLiteral("T:"))) {
                EXPECT_TRUE(ability.reasons.isEmpty()) << kScripts[i][0] << ": " << ability.reasons.join(",").toStdString();
            }
        }
    }
}

TEST_F(SuspendTest, RiftBoltSuspendsThenIsCastWhenTheLastCounterIsRemoved)
{
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk); // main phase: suspending is sorcery speed
    Server_Card *bolt = place(players[0], "Rift Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    Server_Card *exiled = suspend(bolt, 'R');
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(timeOf(exiled), 1);
    EXPECT_EQ(find(players[0], ZoneNames::HAND, "Rift Bolt"), nullptr);
    EXPECT_EQ(pool(players[0], 'R'), 0) << "{R} paid";

    toNextUpkeepOfPlayerZero();
    Server_Card *offer = offerOf(players[0], exiled);
    ASSERT_NE(offer, nullptr) << "the upkeep trigger is offered from exile";
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    confirm(players[0], 0);
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, "Rift Bolt"), nullptr);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Rift Bolt");
    ASSERT_NE(spell, nullptr) << "cast without paying its mana cost";
    EXPECT_FALSE(spell->isOfferedTrigger());
    EXPECT_EQ(spell->getSuspendCastBy(), players[0]->getPlayerId());
}

TEST_F(SuspendTest, UndoOfTheCastPutsTheCardBackWithItsCounter)
{
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk); // main phase: suspending is sorcery speed
    Server_Card *exiled = suspend(place(players[0], "Rift Bolt", ZoneNames::HAND), 'R');
    ASSERT_NE(exiled, nullptr);
    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    // The last counter coming off raises its own offer to cast (CR 702.62a), whatever removed it.
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    confirm(players[0], 0);
    ASSERT_NE(find(players[0], ZoneNames::STACK, "Rift Bolt"), nullptr);

    undoResolve(players[0]);
    Server_Card *back = find(players[0], ZoneNames::EXILE, "Rift Bolt");
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(timeOf(back), 0) << "undo reverses the cast only; the upkeep removal stands";
    EXPECT_EQ(back->getSuspendCastBy(), -1);
    Server_Card *onStack = find(players[0], ZoneNames::STACK, "Rift Bolt");
    ASSERT_NE(onStack, nullptr);
    EXPECT_TRUE(onStack->isOfferedTrigger()) << "only the offer is back on the stack";

    // The offer resolves again from the restored card.
    ASSERT_EQ(resolveCmd(players[0], onStack), Response::RespOk);
    confirm(players[0], 0);
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, "Rift Bolt"), nullptr);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Rift Bolt");
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(spell->isOfferedTrigger());
}

TEST_F(SuspendTest, DecliningCastsNothingAndLeavesTheCardInExile)
{
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk); // main phase: suspending is sorcery speed
    Server_Card *exiled = suspend(place(players[0], "Rift Bolt", ZoneNames::HAND), 'R');
    ASSERT_NE(exiled, nullptr);
    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    // The last counter coming off raises its own offer to cast (CR 702.62a), whatever removed it.
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    confirm(players[0], 1);
    Server_Card *still = find(players[0], ZoneNames::EXILE, "Rift Bolt");
    ASSERT_NE(still, nullptr);
    EXPECT_EQ(timeOf(still), 0);
    EXPECT_EQ(find(players[0], ZoneNames::STACK, "Rift Bolt"), nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    toNextUpkeepOfPlayerZero();
    EXPECT_EQ(offerOf(players[0], still), nullptr) << "no time counters: no more upkeep triggers";
}

TEST_F(SuspendTest, AncestralVisionLosesOneCounterAnUpkeepWithoutAQuestion)
{
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk); // main phase: suspending is sorcery speed
    Server_Card *exiled = suspend(place(players[0], "Ancestral Vision", ZoneNames::HAND), 'U');
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(timeOf(exiled), 4);
    toNextUpkeepOfPlayerZero();
    ASSERT_NE(offerOf(players[0], exiled), nullptr);
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no cast offered while counters remain";
    EXPECT_EQ(timeOf(exiled), 3);
    EXPECT_NE(find(players[0], ZoneNames::EXILE, "Ancestral Vision"), nullptr);

    undoResolve(players[0]);
    EXPECT_EQ(timeOf(find(players[0], ZoneNames::EXILE, "Ancestral Vision")), 4) << "undo restores the counter";
}

TEST_F(SuspendTest, OnlyTheOwnersUpkeepTriggers)
{
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk); // main phase: suspending is sorcery speed
    Server_Card *exiled = suspend(place(players[0], "Ancestral Vision", ZoneNames::HAND), 'U');
    ASSERT_NE(exiled, nullptr);
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(phaseCmd(players[1], 1), Response::RespOk);
    EXPECT_EQ(offerOf(players[0], exiled), nullptr);
    EXPECT_EQ(offerOf(players[1], exiled), nullptr);
    EXPECT_EQ(timeOf(exiled), 4);
}

TEST_F(SuspendTest, GargadonCastWithSuspendHasHasteUntilItChangesZones)
{
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk); // main phase: suspending is sorcery speed
    Server_Card *exiled = suspend(place(players[0], "Greater Gargadon", ZoneNames::HAND), 'R');
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(timeOf(exiled), 10);
    exiled->setCounter(exiled->counterIdForType(QStringLiteral("TIME")), 1); // nine upkeeps later
    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    // The last counter coming off raises its own offer to cast (CR 702.62a), whatever removed it.
    ASSERT_EQ(resolveCmd(players[0], offerOf(players[0], exiled)), Response::RespOk);
    confirm(players[0], 0);
    Server_Card *spell = find(players[0], ZoneNames::STACK, "Greater Gargadon");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    Server_Card *beast = find(players[0], ZoneNames::TABLE, "Greater Gargadon");
    ASSERT_NE(beast, nullptr);
    EXPECT_EQ(beast->getSuspendCastBy(), players[0]->getPlayerId());
    EXPECT_TRUE(hasHaste(game, server.library, beast)) << "CR 702.62e";

    ASSERT_EQ(moveCmd(players[0], {beast}, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    Server_Card *inHand = find(players[0], ZoneNames::HAND, "Greater Gargadon");
    ASSERT_NE(inHand, nullptr);
    EXPECT_EQ(inHand->getSuspendCastBy(), -1) << "a zone change ends it";
}

TEST_F(SuspendTest, AHardCastGargadonHasNoHaste)
{
    startGame();
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk); // main phase: suspending is sorcery speed
    Server_Card *beast = place(players[0], "Greater Gargadon", ZoneNames::TABLE);
    ASSERT_NE(beast, nullptr);
    EXPECT_EQ(beast->getSuspendCastBy(), -1);
    EXPECT_FALSE(hasHaste(game, server.library, beast));
}

TEST_F(SuspendTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    ASSERT_EQ(phaseCmd(players[0], 3), Response::RespOk);
    Server_Card *exiled = place(players[0], "Rift Bolt", ZoneNames::EXILE);
    ASSERT_NE(exiled, nullptr);
    toNextUpkeepOfPlayerZero();
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(find(players[0], ZoneNames::EXILE, "Rift Bolt"), nullptr);
}

} // namespace
