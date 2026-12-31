/** @file t8_494_take_control_of_a_spell_on_the_test.cpp
 *  @brief T8-494: ControlSpell takes control of a spell on the stack. The spell keeps its X, its arrows and its
 *         slot in the stack order, goes to its owner's graveyard, and a stolen permanent spell enters under the
 *         new controller; undo puts all of it back. Scripts are made-up cards.
 *  @ingroup Tests
 */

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

#include <QList>
#include <QMap>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_arrow.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code's RNG entry point. Grouped movecard tests share movecard_rng.cpp; a standard test defines it here.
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        sentEvents.append(container);
    }
    QList<GameEventContainer> sentEvents;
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"snatch", "Name:Test Snatch\nManaCost:2 U\nTypes:Instant\n"
               "A:SP$ ControlSpell | ValidTgts$ Card | TargetType$ Spell | Mode$ Gain\n"},
    {"snatchlink", "Name:Test Snatch Link\nManaCost:1 U\nTypes:Instant\n"
                   "A:SP$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack | SubAbility$ DBTake\n"
                   "SVar:DBTake:DB$ ControlSpell | Defined$ Targeted | Mode$ Gain\n"},
    {"ownbolt", "Name:Test Own Bolt\nManaCost:R\nTypes:Instant\n"
                "A:SP$ DealDamage | ValidTgts$ Creature.YouCtrl | NumDmg$ 3\n"},
    {"thief", "Name:Test Thief\nManaCost:2 U\nTypes:Enchantment\n"
              "T:Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | "
              "Execute$ TrigSteal\n"
              "SVar:TrigSteal:DB$ ControlSpell | Defined$ TriggeredSpellAbility | Mode$ Gain | SubAbility$ DBEach\n"
              "SVar:DBEach:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | CopyForEachCanTarget$ Creature\n"},
    {"snatchtwice", "Name:Test Snatch Twice\nManaCost:2 U U\nTypes:Instant\n"
                    "A:SP$ ControlSpell | ValidTgts$ Card | TargetType$ Spell | Mode$ Gain | SubAbility$ DBPass\n"
                    "SVar:DBPass:DB$ ControlSpell | Defined$ Targeted | Mode$ Gain | "
                    "NewController$ NextPlayerToYourRight\n"},
    {"snatchcounter", "Name:Test Snatch Counter\nManaCost:2 U U\nTypes:Instant\n"
                      "A:SP$ ControlSpell | ValidTgts$ Card | TargetType$ Spell | Mode$ Gain | SubAbility$ DBCounter\n"
                      "SVar:DBCounter:DB$ Counter | Defined$ ValidStack Spell.YouCtrl+Other\n"},
    {"snatchcopy", "Name:Test Snatch Copy\nManaCost:2 U U\nTypes:Instant\n"
                   "A:SP$ ControlSpell | ValidTgts$ Card | TargetType$ Spell | Mode$ Gain | SubAbility$ DBCopy\n"
                   "SVar:DBCopy:DB$ CopySpellAbility | Defined$ ValidStack Spell.YouCtrl+Other\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"snatchturn", "Name:Test Snatch Turn\nManaCost:4 U U\nTypes:Instant\n"
                   "A:SP$ ControlSpell | ValidTgts$ Card | TargetType$ Spell | Mode$ Gain | SubAbility$ DBChoose\n"
                   "SVar:DBChoose:DB$ ChangeTargets | Defined$ Targeted | Optional$ True\n"},
    {"snatchturnyou", "Name:Test Snatch Turn You\nManaCost:4 U U\nTypes:Instant\n"
                      "A:SP$ ControlSpell | ValidTgts$ Card | TargetType$ Spell | Mode$ Gain | SubAbility$ DBChoose\n"
                      "SVar:DBChoose:DB$ ChangeTargets | Defined$ Targeted | ValidTgts$ Card | "
                      "TargetType$ Spell.YouCtrl | Optional$ True\n"},
    {"twinbolt", "Name:Test Twin Bolt\nManaCost:1 R\nTypes:Instant\n"
                 "A:SP$ DealDamage | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 2 | NumDmg$ 3\n"},
    {"wardcounter", "Name:Test Ward Counter\nManaCost:1 U\nTypes:Instant\n"
                    "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | TargetValidTargeting$ Creature\n"},
    {"snatchplayer", "Name:Test Snatch Player\nManaCost:2 U\nTypes:Instant\n"
                     "A:SP$ ControlSpell | ValidTgts$ Card | TargetType$ Spell | TargetValidTargeting$ Player | "
                     "Mode$ Gain\n"},
    {"exchanger", "Name:Test Exchanger\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:2/2\n"
                  "A:AB$ ControlSpell | Cost$ T | ValidTgts$ Card | TargetType$ Spell | Mode$ Exchange | "
                  "Remember$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bolt", "Test Snatch", "Test Snatch Link", "Test Bear", "Test Exchanger", "Test Twin Bolt",
          "Test Ward Counter", "Test Bear", "Test Snatch Turn", "Test Snatch Player", "Test Own Bolt", "Test Thief",
          "Test Snatch Twice", "Test Snatch Counter", "Test Snatch Copy", "Test Snatch Turn You"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ControlSpellTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};
    /// The arrows a client shows, from the events sent by send(): per player, by arrow id.
    QMap<int, QMap<int, ServerInfo_Arrow>> shown;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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
                          .maxPlayers = 3,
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
        for (int i = 0; i < 3; ++i) {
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

    /// Moves the first card called @p name from the library or the hand to @p to.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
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

    void recordArrowEvent(const GameEvent &event)
    {
        if (event.HasExtension(Event_CreateArrow::ext)) {
            const ServerInfo_Arrow &info = event.GetExtension(Event_CreateArrow::ext).arrow_info();
            shown[event.player_id()].insert(info.id(), info);
        } else if (event.HasExtension(Event_DeleteArrow::ext)) {
            shown[event.player_id()].remove(event.GetExtension(Event_DeleteArrow::ext).arrow_id());
        }
    }

    void drainSentEvents()
    {
        for (auto *ui : uis) {
            for (const GameEventContainer &container : ui->sentEvents) {
                for (const GameEvent &event : container.event_list()) {
                    recordArrowEvent(event);
                }
            }
            ui->sentEvents.clear();
        }
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        for (auto *ui : uis) {
            ui->sentEvents.clear();
        }
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        // A rewind resync (for example when an undo gives a card back its old id) sends the events and full state
        // inside processGameCommand; otherwise they stay in ges until the caller sends them.
        drainSentEvents();
        for (const auto *item : ges.getGameEventList()) {
            recordArrowEvent(item->getGameEvent());
        }
        ges.sendToGame(game);
        drainSentEvents();
        return response;
    }

    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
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

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// An arrow from @p source on @p from's stack to @p target (a card in whatever zone it is in), or to @p to.
    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(target ? target->getZone()->getPlayer()->getPlayerId() : to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
    }

    static QList<Server_Arrow *> arrowsFrom(Server_Player *player, const Server_Card *card)
    {
        QList<Server_Arrow *> result;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card) {
                result.append(arrow);
            }
        }
        return result;
    }

    /// The arrows a client shows that start at @p card where it is now, as (player whose arrow it is, target card id).
    QList<QPair<int, int>> shownFrom(const Server_Card *card) const
    {
        QList<QPair<int, int>> result;
        for (auto player = shown.cbegin(); player != shown.cend(); ++player) {
            for (const ServerInfo_Arrow &info : player.value()) {
                if (info.start_player_id() == card->getZone()->getPlayer()->getPlayerId() &&
                    info.start_card_id() == card->getId()) {
                    result.append({player.key(), info.target_card_id()});
                }
            }
        }
        return result;
    }

    int shownCount() const
    {
        int total = 0;
        for (const auto &arrows : shown) {
            total += int(arrows.size());
        }
        return total;
    }

    /// An arrow @p drawer draws from a spell on @p holder's stack to the card @p target.
    Response::ResponseCode
    pointFrom(Server_Player *drawer, Server_Player *holder, Server_Card *spell, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(holder->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(target->getZone()->getName().toStdString());
        cmd->set_target_card_id(target->getId());
        return send(drawer, command);
    }

    Response::ResponseCode deleteArrowCmd(Server_Player *player, int arrowId)
    {
        GameCommand command;
        command.MutableExtension(Command_DeleteArrow::ext)->set_arrow_id(arrowId);
        return send(player, command);
    }

    static bool inGrave(Server_Player *player, Server_Card *card)
    {
        return zone(player, ZoneNames::GRAVE)->getCards().contains(card);
    }

    /// player 1 casts Test Bolt at @p target and player 0 takes it with Test Snatch; the stolen bolt.
    Server_Card *stolenBolt(Server_Card *target)
    {
        Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
        Server_Card *snatch = place(players[0], "Test Snatch", ZoneNames::HAND);
        EXPECT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        EXPECT_EQ(arrowTo(players[1], bolt, players[2], target), Response::RespOk);
        EXPECT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        EXPECT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
        EXPECT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
        EXPECT_EQ(bolt->getZone()->getPlayer(), players[0]);
        return bolt;
    }

    static int tableSize(Server_Player *player)
    {
        return zone(player, ZoneNames::TABLE)->getCards().size();
    }

    /// Activates ability 0 of @p source aimed at @p target and resolves it.
    Response::ResponseCode activateAt(Server_Player *player, Server_Card *source, Server_Card *target)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        ges.sendToGame(game);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *token = zone(player, ZoneNames::STACK)->getCards().last();
        if (arrowTo(player, token, player, target) != Response::RespOk) {
            return Response::RespContextError;
        }
        return resolveCmd(player, token);
    }
};

QStringList reasonsFor(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no ability read")} : support.abilities[0].reasons;
}

} // namespace

TEST(ControlSpellSupportTest, ReadsTheTargetCardFormsAndRefusesTheRest)
{
    EXPECT_TRUE(reasonsFor("ControlSpell | ValidTgts$ Card | TargetType$ Spell | Mode$ Gain").isEmpty());
    EXPECT_TRUE(reasonsFor("ControlSpell | ValidTgts$ Card.nonCreature | TargetType$ Spell | Mode$ Gain").isEmpty());
    EXPECT_TRUE(reasonsFor("ControlSpell | Defined$ Targeted | Mode$ Gain").isEmpty());
    EXPECT_TRUE(
        reasonsFor("ControlSpell | Defined$ TriggeredSpellAbility | Mode$ Exchange | Remember$ True").isEmpty());
    // No target and no Defined$: nothing to take control of.
    EXPECT_FALSE(reasonsFor("ControlSpell | Mode$ Gain").isEmpty());
    // Unknown mode, unknown Defined$ form and an unknown parameter stay manual.
    EXPECT_FALSE(reasonsFor("ControlSpell | ValidTgts$ Card | Mode$ Bogus").isEmpty());
    EXPECT_FALSE(reasonsFor("ControlSpell | Defined$ SourceFirstSpell | Mode$ Gain").isEmpty());
    // t8-644: TargetValidTargeting$ with a target is read (the server narrows the spells it offers); without a target
    // there is nothing to narrow.
    EXPECT_TRUE(reasonsFor("ControlSpell | ValidTgts$ Card | TargetType$ Spell | Mode$ Gain | "
                           "TargetValidTargeting$ Creature")
                    .isEmpty());
    EXPECT_FALSE(
        reasonsFor("ControlSpell | Defined$ Targeted | Mode$ Gain | TargetValidTargeting$ Creature").isEmpty());
    // The GainControl half of Sudden Substitution: a filtered remembering and the imprinted card's controller.
    const rules::ControlSpec gain = rules::ControlSpec::parse(rules::ScriptAbility::parse(
        "DB$ GainControl | Defined$ Remembered.Creature | NewController$ ImprintedController"));
    EXPECT_TRUE(gain.isSupported()) << gain.reasons.join(',').toStdString();
    // Its ControlSpell half hands the spell to the player an earlier link remembered.
    rules::ControlSpellSpec toRemembered;
    ASSERT_TRUE(rules::ControlSpellSpec::parse(
        rules::ScriptAbility::parse(
            "DB$ ControlSpell | Defined$ Targeted | NewController$ Player.IsRemembered | Mode$ Gain"),
        toRemembered));
    EXPECT_TRUE(toRemembered.isSupported()) << toRemembered.reasons.join(',').toStdString();
}

TEST_F(ControlSpellTest, StealsASpellKeepingItsXAndArrows)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], bear), Response::RespOk);
    bolt->setXPaid(3);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    ASSERT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(bolt->getZone()->getPlayer(), players[0]) << "the spell is on the taker's stack";
    EXPECT_EQ(bolt->getXPaid(), 3) << "a stolen X spell keeps X";
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1) << "the spell keeps its arrow, now its new controller's";
    EXPECT_EQ(arrows.first()->getTargetItem(), bear);
    EXPECT_TRUE(arrowsFrom(players[1], bolt).isEmpty()) << "the old controller no longer has it";

    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk);
    EXPECT_TRUE(zone(players[2], ZoneNames::GRAVE)->getCards().contains(bear)) << "it still hits the same target";
}

TEST_F(ControlSpellTest, TheStolenSpellGoesToItsOwnersGraveyard)
{
    startGame();
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch", ZoneNames::HAND);
    ASSERT_TRUE(bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk) << "the taker resolves it";
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().contains(bolt)) << "it goes to its owner's graveyard";
    EXPECT_FALSE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(bolt));
}

TEST_F(ControlSpellTest, AStolenPermanentSpellEntersUnderTheNewController)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch", ZoneNames::HAND);
    ASSERT_TRUE(bear && snatch);
    ASSERT_EQ(moveCmd(players[1], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], bear), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), 1) << "the permanent enters under the taker";
    EXPECT_EQ(tableSize(players[1]), 0);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
}

TEST_F(ControlSpellTest, TheStackOrderIsUnchanged)
{
    startGame();
    Server_Card *first = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *second = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch", ZoneNames::HAND);
    ASSERT_TRUE(first && second && snatch);
    ASSERT_EQ(moveCmd(players[0], {first}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[1], {second}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], first), Response::RespOk);
    ASSERT_EQ(game->globalStackIndexOf(players[0]->getPlayerId(), first->getId()), 0);
    ASSERT_EQ(game->globalStackIndexOf(players[1]->getPlayerId(), second->getId()), 1);

    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    EXPECT_EQ(game->globalStackIndexOf(players[0]->getPlayerId(), first->getId()), 0)
        << "the stolen spell keeps its slot";
    EXPECT_EQ(game->globalStackIndexOf(players[1]->getPlayerId(), second->getId()), 1);
}

TEST_F(ControlSpellTest, UndoTakesTheSpellBackToItsControllerAndSlot)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int originalId = bolt->getId();
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    ASSERT_EQ(bolt->getZone()->getPlayer(), players[0]);
    ASSERT_TRUE(bolt->getAnnotation().contains(QStringLiteral("Owner: B")));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getPlayer(), players[1]) << "back on its controller's stack";
    EXPECT_EQ(game->globalStackIndexOf(players[1]->getPlayerId(), bolt->getId()), 0) << "and in its slot";
    const QList<Server_Arrow *> arrows = arrowsFrom(players[1], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), bear);
    EXPECT_EQ(bolt->getId(), originalId) << "#4501: the spell gets back the id it had on its controller's stack";
    EXPECT_FALSE(bolt->getAnnotation().contains(QStringLiteral("Owner:"))) << bolt->getAnnotation().toStdString();
}

// #2906: undoing a steal draws the taker's own arrow to the stolen spell again, on the spell's old stack.
TEST_F(ControlSpellTest, UndoRedrawsTheStealersOwnArrowToTheSpell)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    ASSERT_EQ(bolt->getZone()->getPlayer(), players[0]);
    // The old controller's stack gets a card that takes the id the spell had there.
    Server_Card *filler = place(players[1], "Test Bear", ZoneNames::STACK);
    ASSERT_TRUE(filler);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(bolt->getZone()->getPlayer(), players[1]);
    Server_Card *snatchBack = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        snatchBack = card;
    }
    ASSERT_TRUE(snatchBack);
    const QList<Server_Arrow *> own = arrowsFrom(players[0], snatchBack);
    ASSERT_EQ(own.size(), 1) << "the stealer's own arrow is drawn again";
    EXPECT_EQ(own.first()->getTargetItem(), bolt) << "to the spell as it is back on its old stack";
}

TEST_F(ControlSpellTest, StealsWhatAnEarlierLinkTargeted)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch Link", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getPlayer(), players[0]);
}

// Mode$ Exchange (Perplexing Chimera): the spell and the source permanent swap controllers in one step.
TEST_F(ControlSpellTest, ExchangeSwapsTheSpellAndThePermanentAndUndoRestoresBoth)
{
    startGame();
    Server_Card *exchanger = place(players[0], "Test Exchanger", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_TRUE(exchanger && bolt);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], nullptr), Response::RespOk);

    ASSERT_EQ(activateAt(players[0], exchanger, bolt), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getPlayer(), players[0]) << "the spell goes to the permanent's controller";
    ASSERT_EQ(exchanger->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(exchanger->getZone()->getPlayer(), players[1]) << "the permanent goes to the spell's controller";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getPlayer(), players[1]);
    EXPECT_EQ(exchanger->getZone()->getPlayer(), players[0]);
}

// #2853: another player's arrow from your spell is only a pointer.
TEST_F(ControlSpellTest, AnotherPlayersArrowIsNeitherTheTargetNorASecondOne)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *own = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *twin = place(players[0], "Test Twin Bolt", ZoneNames::HAND);
    ASSERT_TRUE(bear && own && twin);
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(pointFrom(players[1], players[0], twin, own), Response::RespOk);
    EXPECT_NE(resolveCmd(players[0], twin), Response::RespOk) << "the caster chose no target";
    EXPECT_FALSE(inGrave(players[0], own));

    ASSERT_EQ(arrowTo(players[0], twin, players[2], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk);
    EXPECT_TRUE(inGrave(players[2], bear));
    EXPECT_FALSE(inGrave(players[0], own)) << "the opponent's pick is not the second target";

    // Undo draws each arrow again for the player who drew it.
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], twin).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], twin).first()->getTargetItem(), bear);
    ASSERT_EQ(arrowsFrom(players[1], twin).size(), 1);
    EXPECT_EQ(arrowsFrom(players[1], twin).first()->getTargetItem(), own);
}

TEST_F(ControlSpellTest, ClientsShowOneArrowAfterTheStealAndAfterUndo)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *bolt = stolenBolt(bear);
    EXPECT_EQ(shownCount(), 1);
    EXPECT_EQ(shownFrom(bolt), (QList<QPair<int, int>>{{players[0]->getPlayerId(), bear->getId()}}));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(bolt->getZone()->getPlayer(), players[1]);
    EXPECT_EQ(shownFrom(bolt), (QList<QPair<int, int>>{{players[1]->getPlayerId(), bear->getId()}}));
    EXPECT_TRUE(arrowsFrom(players[0], bolt).isEmpty());
    ASSERT_EQ(resolveCmd(players[1], bolt), Response::RespOk);
    EXPECT_TRUE(inGrave(players[2], bear));
}

TEST_F(ControlSpellTest, TheNewControllerCanChangeTheTarget)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear && other);
    Server_Card *bolt = stolenBolt(bear);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    const int arrowId = arrowsFrom(players[0], bolt).first()->getId();
    EXPECT_NE(deleteArrowCmd(players[1], arrowId), Response::RespOk) << "no longer the old controller's";
    ASSERT_EQ(deleteArrowCmd(players[0], arrowId), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], other), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk);
    EXPECT_TRUE(inGrave(players[1], other));
    EXPECT_FALSE(inGrave(players[2], bear));
}

// The taker pointed at something with the spell before taking it: that never was a target and doesn't become one.
TEST_F(ControlSpellTest, TheTakersOwnPointerDoesNotBecomeATarget)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *own = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch", ZoneNames::HAND);
    ASSERT_TRUE(bear && own && bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], bear), Response::RespOk);
    ASSERT_EQ(pointFrom(players[0], players[1], bolt, own), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), bear);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[1], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[1], bolt).first()->getTargetItem(), bear);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), own);
}

// Aethersnatch, Commandeer: "gain control of target spell. You may choose new targets for it", in one resolve.
TEST_F(ControlSpellTest, TakingASpellAndChoosingItsNewTargetInOneResolveAndUndo)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch Turn", ZoneNames::HAND);
    ASSERT_TRUE(bear && other && bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    // "You may" first (yes is option 0), then the new target.
    for (int asked = 0; asked < 2 && game->getPendingResolve(); ++asked) {
        const auto &options = game->getPendingResolve()->spec.options;
        unsigned choice = 0;
        for (int i = 0; i < options.size(); ++i) {
            if (options[i].cardId == other->getId() && options[i].playerId == players[1]->getPlayerId()) {
                choice = unsigned(i);
            }
        }
        GameCommand command;
        auto *answer = command.MutableExtension(Command_PromptResponse::ext);
        answer->set_prompt_id(game->getPendingResolve()->promptId);
        answer->add_option(choice);
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(bolt->getZone()->getPlayer(), players[0]);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), other) << "the new target counts";
    EXPECT_EQ(shownFrom(bolt), (QList<QPair<int, int>>{{players[0]->getPlayerId(), other->getId()}}));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(bolt->getZone()->getPlayer(), players[1]);
    EXPECT_TRUE(arrowsFrom(players[0], bolt).isEmpty());
    ASSERT_EQ(arrowsFrom(players[1], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[1], bolt).first()->getTargetItem(), bear) << "back to the old target";
    EXPECT_EQ(shownFrom(bolt), (QList<QPair<int, int>>{{players[1]->getPlayerId(), bear->getId()}}));
}

// TargetValidTargeting$ reads the arrows of the spell's controller, so it sees a stolen spell's targets too.
TEST_F(ControlSpellTest, ACounterspellThatReadsTheTargetsStillSeesThemAfterTheSteal)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *counter = place(players[2], "Test Ward Counter", ZoneNames::HAND);
    ASSERT_TRUE(bear && counter);
    Server_Card *bolt = stolenBolt(bear);
    ASSERT_EQ(moveCmd(players[2], {counter}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[2], counter, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[2], counter), Response::RespOk);
    EXPECT_TRUE(inGrave(players[1], bolt)) << "countered, to its owner's graveyard";
}

// t8-644: TargetValidTargeting$ on ControlSpell: only a spell that targets what the filter names can be taken.
TEST_F(ControlSpellTest, TargetValidTargetingTakesASpellThatTargetsAPlayer)
{
    startGame();
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch Player", ZoneNames::HAND);
    ASSERT_TRUE(bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getPlayer(), players[0]) << "a spell aimed at a player is taken";
}

TEST_F(ControlSpellTest, TargetValidTargetingLeavesASpellThatTargetsAPermanent)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch Player", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    // Either the arrow or the resolve is refused; the bolt stays with its controller.
    if (arrowTo(players[0], snatch, players[0], bolt) == Response::RespOk) {
        resolveCmd(players[0], snatch);
    }
    EXPECT_EQ(bolt->getZone()->getPlayer(), players[1]) << "a spell aimed at a creature is not taken";
}

// #2906: a stolen "target creature you control" spell is judged for its new controller: the taker picks among their
// own creatures (CR 115.1, 601.2c), not the old controller's.
TEST_F(ControlSpellTest, ANewTargetOfAStolenSpellIsJudgedForTheNewController)
{
    startGame();
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirsToo = place(players[1], "Test Bear", ZoneNames::TABLE); // not the current target
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Own Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch Turn", ZoneNames::HAND);
    ASSERT_TRUE(theirs && theirsToo && mine && bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[1], theirs), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    for (int asked = 0; asked < 2 && game->getPendingResolve(); ++asked) {
        const auto &options = game->getPendingResolve()->spec.options;
        unsigned choice = 0;
        bool found = false;
        for (int i = 0; i < options.size(); ++i) {
            EXPECT_FALSE(options[i].cardId == theirsToo->getId() && options[i].playerId == players[1]->getPlayerId())
                << "the old controller's other creature is not a legal pick for the taker";
            if (options[i].cardId == mine->getId() && options[i].playerId == players[0]->getPlayerId()) {
                choice = unsigned(i);
                found = true;
            }
        }
        const bool picksTarget =
            std::any_of(options.begin(), options.end(), [](const auto &o) { return o.cardId >= 0; });
        if (picksTarget) { // the yes / no prompt comes first
            ASSERT_TRUE(found) << "the taker's own creature is offered";
        }
        GameCommand command;
        auto *answer = command.MutableExtension(Command_PromptResponse::ext);
        answer->set_prompt_id(game->getPendingResolve()->promptId);
        answer->add_option(choice);
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(bolt->getZone()->getPlayer(), players[0]);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), mine) << "the taker's own creature";
}

// #2906, CR 115.1: a `TargetType$ Spell.YouCtrl` link reads the spell after the steal, so the taker's spell passes.
TEST_F(ControlSpellTest, TargetTypeYouCtrlJudgesTheSpellJustStolenAsTheTakers)
{
    startGame();
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Own Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch Turn You", ZoneNames::HAND);
    ASSERT_TRUE(theirs && bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[1], theirs), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getPlayer(), players[0]) << "the steal ran, so the automated plan was accepted";
    EXPECT_NE(game->getPendingResolve(), nullptr) << "the taker is asked about the new target";
}

// #2906, CR 707.10 and 115.1: a copy of a spell stolen earlier in the same resolve is aimed for the new controller.
TEST_F(ControlSpellTest, ACopyOfAStolenSpellIsJudgedForTheNewController)
{
    startGame();
    place(players[0], "Test Thief", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Own Bolt", ZoneNames::HAND);
    ASSERT_TRUE(theirs && mine && bolt);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[1], theirs), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_TRUE(offer) << "the Thief's trigger is offered to its controller";
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    ASSERT_EQ(bolt->getZone()->getPlayer(), players[0]) << "the spell was taken";
    QList<Server_Card *> copies;
    for (Server_Player *player : {players[0], players[1]}) {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card != bolt && !card->isOfferedTrigger()) {
                copies.append(card);
            }
        }
    }
    ASSERT_EQ(copies.size(), 1) << "one copy: the only creature the new controller can target";
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], copies.first());
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), mine);
}

// #2906: a second ControlSpell in the same plan starts from where the first one put the spell.
TEST_F(ControlSpellTest, ASecondStealInTheSamePlanStartsFromTheFirst)
{
    startGame();
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch Twice", ZoneNames::HAND);
    ASSERT_TRUE(bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    // Seats are A, B, C: the next player to A's right is C.
    EXPECT_EQ(bolt->getZone()->getPlayer(), players[2]) << "the second link passed it on";
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(arrowsFrom(players[2], bolt).size(), 1) << "its target arrow went with it";
    EXPECT_TRUE(arrowsFrom(players[0], bolt).isEmpty());
    EXPECT_TRUE(arrowsFrom(players[1], bolt).isEmpty());
}

// #2906, CR 115.1: a later link's "spell you control" is read after the steal, so the stolen spell is the taker's.
TEST_F(ControlSpellTest, ACounterOfSpellsYouControlSeesTheSpellJustStolen)
{
    startGame();
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch Counter", ZoneNames::HAND);
    ASSERT_TRUE(bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    EXPECT_NE(bolt->getZone()->getName(), QString(ZoneNames::STACK)) << "the stolen spell now counts as the taker's";
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().contains(bolt))
        << "a countered spell goes to its owner's graveyard, not the taker's (CR 108.3, 400.3)";
    EXPECT_FALSE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(bolt));
}

TEST_F(ControlSpellTest, ACopyOfSpellsYouControlSeesTheSpellJustStolen)
{
    startGame();
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *snatch = place(players[0], "Test Snatch Copy", ZoneNames::HAND);
    ASSERT_TRUE(bolt && snatch);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], bolt, players[2], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {snatch}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], snatch, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snatch), Response::RespOk);
    int boltsOnStack = 0;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        boltsOnStack += card->getName() == QLatin1String("Test Bolt") ? 1 : 0;
    }
    EXPECT_EQ(boltsOnStack, 2) << "the stolen spell and its copy";
}
