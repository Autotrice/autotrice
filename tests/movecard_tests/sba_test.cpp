/** @file sba_test.cpp
 *  @brief Tests for computeAdvisorySbas: advisory state-based actions read from the board.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/remembered_object.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// RNG_Abstract *rng is provided by movecard_rng.cpp (sba_test is in grouped-tests.cmake).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"legend", "Name:Test Legend\nManaCost:1 W\nTypes:Legendary Creature Human\nPT:3/3\n"},
    {"other legend", "Name:Test Other Legend\nManaCost:1 W\nTypes:Legendary Creature Human\nPT:1/1\n"},
    {"mirror", "Name:Test Mirror\nManaCost:3\nTypes:Artifact\n"
               "S:Mode$ IgnoreLegendRule | ValidCard$ Permanent.YouCtrl | Description$ No legend rule.\n"},
    {"opp mirror", "Name:Test Opp Mirror\nManaCost:3\nTypes:Artifact\n"
                   "S:Mode$ IgnoreLegendRule | ValidCard$ Creature.OppCtrl | Description$ No legend rule for your "
                   "opponents' creatures.\n"},
    {"aura", "Name:Test Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "A:SP$ Attach | Cost$ W | ValidTgts$ Creature | AILogic$ Pump\n"},
    {"curse", "Name:Test Curse\nManaCost:R\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
              "A:SP$ Attach | Cost$ R | ValidTgts$ Player | AILogic$ Curse\n"},
    {"star", "Name:Test Star\nManaCost:3\nTypes:Creature Elemental\nPT:*/*\n"},
    {"shifter", "Name:Test Shifter\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature | AddType$ Artifact\n"},
    {"god", "Name:Test God\nManaCost:3 B\nTypes:Legendary Enchantment Creature God\nPT:2/2\n"
            "S:Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | CheckSVar$ X | SVarCompare$ LT5\n"
            "SVar:X:Count$Devotion.Black\n"},
    {"shrine", "Name:Test Shrine\nManaCost:B B B B\nTypes:Enchantment\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"clone",
     "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
     "K:ETBReplacement:Copy:DBCopy:Optional\n"
     "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | SpellDescription$ You may have CARDNAME enter as a copy.\n"},
    {"walker", "Name:Test Walker\nManaCost:X\nTypes:Artifact Creature Construct\nPT:0/0\n"
               "K:etbCounter:P1P1:1\n"},
    {"vanilla", "Name:Test Vanilla Zero\nManaCost:0\nTypes:Creature Spirit\nPT:0/0\n"},
    {"warden", "Name:Test Warden\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Riot\n"},
    {"pwalker", "Name:Test Pyre Walker\nManaCost:2 R\nTypes:Planeswalker Test\nLoyalty:3\n"
                "A:AB$ GainLife | Cost$ SubCounter<3/LOYALTY> | Planeswalker$ True | LifeAmount$ 4\n"},
    {"blank walker", "Name:Test Blank Walker\nManaCost:2 R\nTypes:Planeswalker Test\n"},
    {"white ward", "Name:Test White Ward\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                   "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                   "AddKeyword$ Protection:Card.White:white:Card.CardUID_HostCardUID\n"},
    {"chosen ward", "Name:Test Chosen Ward\nManaCost:2 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                    "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                    "AddKeyword$ Protection:Card.ChosenColor:chosenColor:Card.CardUID_HostCardUID\n"},
    {"blessing", "Name:Test Blessing\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                 "AddKeyword$ Protection:Card.ChosenColor:chosenColor:Aura.ControlledBy "
                 "Player.PlayerUID_HostCardControllerUID,Equipment.ControlledBy "
                 "Player.PlayerUID_HostCardControllerUID:SBA\n"},
    {"grave aura", "Name:Test Grave Aura\nManaCost:1 B\nTypes:Enchantment Aura\n"
                   "K:Enchant:Creature.inZoneGraveyard:creature card in a graveyard\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"},
    {"wall", "Name:Test Wall\nManaCost:1\nTypes:Artifact Fortification\nK:Fortify:1\n"},
    {"bestow", "Name:Test Bestow\nManaCost:1 W\nTypes:Enchantment Creature Spirit\nPT:1/1\nK:Bestow:3 W\n"
               "K:Enchant:Creature\n"},
    {"drain", "Name:Test Drain\nManaCost:B\nTypes:Instant\n"
              "A:SP$ ChangeZone | ValidTgts$ Artifact | Origin$ Battlefield | Destination$ Hand | "
              "SubAbility$ DBDiscard\n"
              "SVar:DBDiscard:DB$ Discard | Defined$ TargetedOwner | NumCards$ 1 | Mode$ TgtChoose | "
              "SubAbility$ DBDrop\n"
              "SVar:DBDrop:DB$ PumpAll | ValidCards$ Creature.YouCtrl | NumDef$ -2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear",         "Test Bear",   "Test Legend",     "Test Legend", "Test Legend",
                             "Test Other Legend", "Test Mirror", "Test Opp Mirror", "Test Aura",   "Test Aura",
                             "Test Curse",        "Test Star",   "Test Shifter",    "Test Clone",  "Test Walker",
                             "Test Vanilla Zero", "Test Warden", "Test Warden",     "Test Bestow", "Test Pyre Walker",
                             "Test Blank Walker", "Test God",    "Test Shrine",     "Test Blade",  "Test Wall",
                             "Test Drain"}) {
        deck.addCard(name, "main");
    }
    for (const char *name :
         {"Test White Ward", "Test White Ward", "Test Chosen Ward", "Test Blessing", "Test Grave Aura"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Aura", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SbaTest : public ::testing::Test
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

    /// Takes the first card called @p name from the library to @p zoneName without a command.
    Server_Card *putQuietIn(Server_Player *player, const QString &name, const char *zoneName)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *to = zone(player, zoneName);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }

    int addWatchingEffect(Server_Player *controller, Server_Card *source, const QList<Server_Card *> &watched)
    {
        EffectStatic effect;
        effect.controllerId = controller->getPlayerId();
        effect.sourcePlayerId = controller->getPlayerId();
        effect.sourceCardId = source->getId();
        effect.sourceCard = source;
        effect.remembers = true;
        for (Server_Card *card : watched) {
            effect.remembered.append(recordObject(card));
        }
        effect.exileOnMoved = true;
        return game->addEffectStatic(effect);
    }

    int addWatchingEffect(Server_Player *controller, Server_Card *source, Server_Card *watched)
    {
        return addWatchingEffect(controller, source, QList<Server_Card *>{watched});
    }

    bool effectRuns(int id) const
    {
        for (const EffectStatic &effect : game->getEffectStatics()) {
            if (effect.id == id) {
                return true;
            }
        }
        return false;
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

    /// Sets a counter without a command, so no state-based action runs. A later command would, so put cards first.
    void rawCounter(Server_Card *card, const char *type, int value)
    {
        ASSERT_TRUE(card->setCounterByType(type, value));
        GameEventStorage ges;
        game->recomputeStatics(ges);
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
};

TEST_F(SbaTest, EmptyBoardHasNoFindings)
{
    EXPECT_TRUE(sbas().isEmpty());
    put(players[0], "Test Bear");
    put(players[1], "Forest");
    EXPECT_TRUE(sbas().isEmpty());
}

TEST_F(SbaTest, LegendRuleNamesTheDuplicates)
{
    Server_Card *a = put(players[0], "Test Legend");
    EXPECT_TRUE(sbasOfKind(SbaFinding::LegendRule).isEmpty());
    Server_Card *b = put(players[0], "Test Legend");
    const QList<SbaFinding> got = sbasOfKind(SbaFinding::LegendRule);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].playerId, players[0]->getPlayerId());
    EXPECT_EQ(got[0].cardIds, (QList<int>{a->getId(), b->getId()}));
    EXPECT_TRUE(got[0].reason.contains("Test Legend"));
    Server_Card *c = put(players[0], "Test Legend");
    const QList<SbaFinding> three = sbasOfKind(SbaFinding::LegendRule);
    ASSERT_EQ(three.size(), 1); // one finding per name, not one per pair
    EXPECT_EQ(three[0].cardIds, (QList<int>{a->getId(), b->getId(), c->getId()}));
}

TEST_F(SbaTest, LegendRuleIsPerControllerAndPerName)
{
    put(players[0], "Test Legend");
    put(players[1], "Test Legend");
    put(players[0], "Test Other Legend");
    put(players[0], "Test Bear");
    put(players[0], "Test Bear"); // not legendary
    EXPECT_TRUE(sbasOfKind(SbaFinding::LegendRule).isEmpty());
}

TEST_F(SbaTest, LegendRuleSkippedWhileSomethingDisablesIt)
{
    put(players[0], "Test Legend");
    put(players[0], "Test Legend");
    Server_Card *mirror = put(players[0], "Test Mirror");
    EXPECT_TRUE(sbasOfKind(SbaFinding::LegendRule).isEmpty());
    mirror->setFaceDown(true); // a face-down permanent has no abilities
    EXPECT_EQ(sbasOfKind(SbaFinding::LegendRule).size(), 1);
}

TEST_F(SbaTest, LegendRuleExemptionFollowsValidCardAndEndsWithItsSource)
{
    put(players[0], "Test Legend");
    put(players[0], "Test Legend");
    ASSERT_EQ(sbasOfKind(SbaFinding::LegendRule).size(), 1);
    // A static that exempts only its controller's permanents does nothing for another player's duplicates.
    Server_Card *mirror = put(players[1], "Test Mirror");
    ASSERT_NE(mirror, nullptr);
    EXPECT_EQ(sbasOfKind(SbaFinding::LegendRule).size(), 1);
    // One that exempts the opponent's creatures covers them, and stops when it leaves the battlefield.
    Server_Card *oppMirror = put(players[1], "Test Opp Mirror");
    ASSERT_NE(oppMirror, nullptr);
    EXPECT_TRUE(sbasOfKind(SbaFinding::LegendRule).isEmpty());
    move(players[1], oppMirror, ZoneNames::GRAVE);
    EXPECT_EQ(sbasOfKind(SbaFinding::LegendRule).size(), 1);
}

TEST_F(SbaTest, ZeroToughnessFromMinusCounters)
{
    Server_Card *bear = put(players[0], "Test Warden"); // a card the server won't move, so the finding stays
    counter(players[0], bear, "-1/-1", 1);
    EXPECT_EQ(bear->getPT(), "1/1");
    EXPECT_TRUE(sbasOfKind(SbaFinding::ZeroToughness).isEmpty());
    counter(players[0], bear, "-1/-1", 3);
    EXPECT_EQ(bear->getPT(), "-1/-1");
    const QList<SbaFinding> got = sbasOfKind(SbaFinding::ZeroToughness);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].playerId, players[0]->getPlayerId());
    EXPECT_EQ(got[0].cardIds, (QList<int>{bear->getId()}));
    EXPECT_TRUE(got[0].reason.contains("-1"));
}

TEST_F(SbaTest, ZeroToughnessSkipsUnknownPtAndNonCreatures)
{
    Server_Card *star = put(players[0], "Test Star"); // */*: never computed
    counter(players[0], star, "-1/-1", 5);
    Server_Card *forest = put(players[0], "Forest");
    forest->setPT("0/0"); // not a creature, whatever the P/T says
    EXPECT_TRUE(sbasOfKind(SbaFinding::ZeroToughness).isEmpty());
}

TEST_F(SbaTest, UnattachedAuraUntilAttached)
{
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Test Aura");
    const QList<SbaFinding> got = sbasOfKind(SbaFinding::UnattachedAura);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].playerId, players[0]->getPlayerId());
    EXPECT_EQ(got[0].cardIds, (QList<int>{aura->getId()}));
    attach(players[0], aura, bear);
    EXPECT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty());
}

/// DanFLewis/cockatrice-commander#1179: an Aura whose creature left the battlefield goes to its owner's graveyard
/// (CR 704.5m), as one undo unit, with an SBA_UNATTACHED_AURA notice that says so.
TEST_F(SbaTest, AuraWhoseCreatureLeftGoesToTheGraveyard)
{
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Test Aura");
    attach(players[0], aura, bear);
    ASSERT_EQ(aura->getParentCard(), bear);
    move(players[1], bear, ZoneNames::GRAVE); // the creature dies
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Aura"), 1);
    const auto notices = noticesOf(Event_GameLogNotice::SBA_UNATTACHED_AURA);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_name(), "Test Aura");
    EXPECT_TRUE(QString::fromStdString(notices[0].reason()).contains("graveyard"));
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_EQ(game->lastResolveRecord().spellName, QStringLiteral("State-based actions"));

    // Undo brings the Aura back, unattached, and the server leaves it to the players this time.
    // #3431: the record belongs to the player whose command it followed, so their undo asks nobody.
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[1], undo), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 1);
    say(players[0]);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 1);
}

/// The Aura falls off when its creature dies to a state-based action too (zero toughness), in the same pass.
TEST_F(SbaTest, AuraOnACreatureThatDiesToZeroToughnessFollowsIt)
{
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Aura");
    attach(players[0], aura, bear);
    counter(players[0], bear, "-1/-1", 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Aura"), 1);
}

/// An Aura a player put on the battlefield by hand and hasn't attached yet is only reported, and so is a card with
/// bestow (a bestowed Aura stays as a creature), and an Aura re-attached after its host left stays attached.
TEST_F(SbaTest, OnlyAnAuraThatFellOffIsMoved)
{
    put(players[0], "Test Aura"); // never attached
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 1);
    EXPECT_EQ(noticesOf(Event_GameLogNotice::SBA_UNATTACHED_AURA).size(), 1);

    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *bestow = put(players[0], "Test Bestow");
    attach(players[0], bestow, bear);
    move(players[1], bear, ZoneNames::GRAVE);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bestow"), 1);
}

/// #4184: "This effect doesn't remove White Ward." The Ward stays, a white Aura that was there falls off (CR 704.5m).
TEST_F(SbaTest, AWardStaysAndAnotherWhiteAuraFallsOff)
{
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Aura");
    attach(players[0], aura, bear);
    say(players[0]);
    ASSERT_EQ(aura->getParentCard(), bear);

    Server_Card *ward = put(players[0], "Test White Ward");
    attach(players[0], ward, bear);
    say(players[0]);
    EXPECT_EQ(ward->getParentCard(), bear);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test White Ward"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Aura"), 1);
    const auto notices = noticesOf(Event_GameLogNotice::SBA_UNATTACHED_AURA);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_TRUE(QString::fromStdString(notices[0].reason()).contains("protection"));

    // Undo puts the Aura back on the creature, and the server leaves it there.
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    say(players[0]);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Aura"), 0);
    EXPECT_EQ(bear->getAttachedCards().size(), 2);
    EXPECT_EQ(ward->getParentCard(), bear);
}

/// Each Ward's effect spares only that Ward, so two of them remove each other.
TEST_F(SbaTest, TwoWardsOfTheSameColorRemoveEachOther)
{
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *first = put(players[0], "Test White Ward");
    Server_Card *second = put(players[0], "Test White Ward");
    attach(players[0], first, bear);
    attach(players[0], second, bear);
    say(players[0]);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test White Ward"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test White Ward"), 2);
}

/// Pentarch Ward and Benevolent Blessing with white chosen keep themselves attached too.
TEST_F(SbaTest, AWardOfAChosenColorStays)
{
    for (const char *name : {"Test Chosen Ward", "Test Blessing"}) {
        Server_Card *bear = put(players[0], "Test Bear");
        Server_Card *ward = put(players[0], name);
        ward->setChosenColor(QStringLiteral("White"));
        attach(players[0], ward, bear);
        say(players[0]);
        EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, name), 1) << name;
        EXPECT_EQ(ward->getParentCard(), bear) << name;
    }
}

/// #4185, #4172: Animate Dead with the return and the attach done by hand stays on the creature, and goes to the
/// graveyard with it, although the dead creature is the card it enchanted in the graveyard before.
TEST_F(SbaTest, AGraveyardAuraAttachedByHandStaysUntilItsCreatureDies)
{
    Server_Card *bear = move(players[0], put(players[0], "Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    Server_Card *aura = putQuiet(players[0], "Test Grave Aura");
    ASSERT_NE(aura, nullptr);
    aura->setEnchantedGraveHost(bear->getId(), players[0]->getPlayerId());
    say(players[0]);
    EXPECT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty());

    // The player moves the card and attaches the Aura by hand before the next state-based check.
    {
        CardToMove toTable;
        toTable.set_card_id(bear->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&toTable},
                                       zone(players[0], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }
    bear = zone(players[0], ZoneNames::TABLE)->getCard(bear->getId());
    ASSERT_NE(bear, nullptr);
    attach(players[0], aura, bear);
    say(players[0]);
    ASSERT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Grave Aura"), 1);
    EXPECT_EQ(aura->getParentCard(), bear);

    bear = move(players[0], bear, ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Grave Aura"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Grave Aura"), 1);
}

TEST_F(SbaTest, CurseThatEnchantsAPlayerIsReportedUntilItIsOnOne)
{
    // AURA-SBA: a Curse is an Aura too, so on nothing it is reported (CR 704.5m); on a player it is attached.
    Server_Card *curse = put(players[0], "Test Curse");
    EXPECT_EQ(sbasOfKind(SbaFinding::UnattachedAura).size(), 1);
    curse->setEnchantedPlayerId(players[1]->getPlayerId());
    EXPECT_TRUE(sbasOfKind(SbaFinding::UnattachedAura).isEmpty());
}

TEST_F(SbaTest, CounterCancellationReportsMinimumAndChangesNothing)
{
    Server_Card *bear = put(players[0], "Test Bear");
    rawCounter(bear, "+1/+1", 3);
    EXPECT_TRUE(sbasOfKind(SbaFinding::CounterCancel).isEmpty());
    rawCounter(bear, "-1/-1", 2);
    const QString pt = bear->getPT();
    const QMap<int, int> counters = bear->getCounters();
    const QList<SbaFinding> got = sbasOfKind(SbaFinding::CounterCancel);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].amount, 2);
    EXPECT_EQ(got[0].cardIds, (QList<int>{bear->getId()}));
    // Read-only: nothing on the card moved, and a second call sees the same board.
    EXPECT_EQ(bear->getPT(), pt);
    EXPECT_EQ(bear->getCounters(), counters);
    EXPECT_EQ(sbasOfKind(SbaFinding::CounterCancel), got);
}

TEST_F(SbaTest, UnnamedCountersDoNotCancel)
{
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounter(200, 2)); // non-canonical plain ids from an old client have no name
    ASSERT_TRUE(bear->setCounter(201, 2));
    EXPECT_TRUE(sbasOfKind(SbaFinding::CounterCancel).isEmpty());

    // Canonical +1/+1 (100) and -1/-1 (101) ids are named automatically and do cancel.
    ASSERT_TRUE(bear->setCounter(100, 2));
    ASSERT_TRUE(bear->setCounter(101, 2));
    EXPECT_EQ(sbasOfKind(SbaFinding::CounterCancel).size(), 1);
}

TEST_F(SbaTest, FaceDownCardsAreIgnored)
{
    Server_Card *a = put(players[0], "Test Legend");
    put(players[0], "Test Legend");
    Server_Card *aura = put(players[0], "Test Aura");
    Server_Card *bear = put(players[0], "Test Warden");
    rawCounter(bear, "+1/+1", 1);
    rawCounter(bear, "-1/-1", 4);
    EXPECT_EQ(sbas().size(), 4); // legend, aura, zero toughness, counters
    a->setFaceDown(true);
    aura->setFaceDown(true);
    bear->setFaceDown(true);
    EXPECT_TRUE(sbas().isEmpty());
}

TEST_F(SbaTest, TypeChangingStaticSkipsTypeChecksButNotCounters)
{
    put(players[0], "Test Legend");
    put(players[0], "Test Legend");
    put(players[0], "Test Aura");
    Server_Card *bear = put(players[0], "Test Warden");
    put(players[1], "Test Shifter");
    rawCounter(bear, "+1/+1", 1);
    rawCounter(bear, "-1/-1", 4);
    const QList<SbaFinding> got = sbas();
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].kind, SbaFinding::CounterCancel);
}

// #3955: a God's type is settled by its devotion, so it doesn't stop the checks for the other permanents.
TEST_F(SbaTest, AGodLeavesTheLegendRuleOn)
{
    put(players[1], "Test God");
    put(players[0], "Test Legend");
    put(players[0], "Test Legend");
    EXPECT_EQ(sbasOfKind(SbaFinding::LegendRule).size(), 1);
}

TEST_F(SbaTest, AGodLeavesTheZeroToughnessCheckOn)
{
    put(players[1], "Test God");
    Server_Card *bear = put(players[0], "Test Bear");
    counter(players[0], bear, "-1/-1", 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(SbaTest, AGodLeavesTheUnattachedAuraCheckOn)
{
    put(players[1], "Test God");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Aura");
    attach(players[0], aura, bear);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 1);
    move(players[0], bear, ZoneNames::GRAVE);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Aura"), 1);
}

TEST_F(SbaTest, AGodDiesOfZeroToughnessOnlyWhileItIsACreature)
{
    Server_Card *god = put(players[0], "Test God");
    counter(players[0], god, "-1/-1", 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test God"), 1); // devotion 1: no creature
    put(players[0], "Test Shrine");
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test God"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test God"), 1);
}

TEST_F(SbaTest, NothingDiesWhileATypeIsInDoubt)
{
    Server_Card *god = put(players[0], "Test God");
    Server_Card *unread = put(players[0], "Forest");
    unread->setManualTypes({"Land"}); // types given by hand: its mana cost, and so the devotion, isn't known
    put(players[0], "Test Shrine");
    counter(players[0], god, "-1/-1", 2);
    Server_Card *bear = put(players[0], "Test Bear");
    counter(players[0], bear, "-1/-1", 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test God"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(sbasOfKind(SbaFinding::ZeroToughness).isEmpty());
}

TEST_F(SbaTest, OutputIsCappedWithOneMoreEntry)
{
    QList<Server_Card *> forests;
    for (int i = 0; i < 30; ++i) {
        forests.append(put(players[i % 2], "Forest"));
        ASSERT_NE(forests.last(), nullptr);
    }
    for (Server_Card *forest : forests) {
        rawCounter(forest, "+1/+1", 1);
        rawCounter(forest, "-1/-1", 1);
    }
    const QList<SbaFinding> got = sbas();
    ASSERT_EQ(got.size(), SBA_FINDING_CAP + 1);
    for (int i = 0; i < SBA_FINDING_CAP; ++i) {
        EXPECT_EQ(got[i].kind, SbaFinding::CounterCancel);
    }
    EXPECT_EQ(got.last().kind, SbaFinding::More);
    EXPECT_EQ(got.last().amount, 5);
    EXPECT_EQ(got.last().playerId, -1);
    EXPECT_TRUE(got.last().cardIds.isEmpty());
}

TEST_F(SbaTest, ExactlyAtTheCapHasNoMoreEntry)
{
    QList<Server_Card *> forests;
    for (int i = 0; i < SBA_FINDING_CAP; ++i) {
        forests.append(put(players[0], "Forest"));
        ASSERT_NE(forests.last(), nullptr);
    }
    for (Server_Card *forest : forests) {
        rawCounter(forest, "+1/+1", 1);
        rawCounter(forest, "-1/-1", 1);
    }
    const QList<SbaFinding> got = sbas();
    EXPECT_EQ(got.size(), SBA_FINDING_CAP);
    EXPECT_NE(got.last().kind, SbaFinding::More);
}

TEST_F(SbaTest, FindingsAreNotDuplicated)
{
    Server_Card *bear = put(players[0], "Test Warden");
    counter(players[0], bear, "-1/-1", 2);
    const QList<SbaFinding> got = sbas();
    // 0/0 with -1/-1 counters only: one zero-toughness finding, nothing else, however often it is asked.
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got[0].kind, SbaFinding::ZeroToughness);
    EXPECT_EQ(sbas(), got);
}

TEST_F(SbaTest, TrustedZeroToughnessMovesAsOneUndoUnit)
{
    Server_Card *bear = put(players[0], "Test Bear");
    counter(players[0], bear, "-1/-1", 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::SBA_ZERO_TOUGHNESS).isEmpty());
    counter(players[0], bear, "-1/-1", 2); // 2/2 with two -1/-1 counters: toughness 0
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    const auto notices = noticesOf(Event_GameLogNotice::SBA_ZERO_TOUGHNESS);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_name(), "Test Bear");
    EXPECT_EQ(notices[0].value(), 0);
    EXPECT_TRUE(QString::fromStdString(notices[0].reason()).contains("graveyard"));
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_EQ(game->lastResolveRecord().steps.size(), 1);

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1); // back, and the server leaves it this time
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    const auto after = noticesOf(Event_GameLogNotice::SBA_ZERO_TOUGHNESS);
    ASSERT_EQ(after.size(), 1);
    EXPECT_TRUE(QString::fromStdString(after[0].reason()).contains("move it by hand"));
    say(players[0]);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::SBA_ZERO_TOUGHNESS).isEmpty()); // announced once
}

TEST_F(SbaTest, VanillaZeroZeroDiesOnEntry)
{
    put(players[0], "Test Vanilla Zero");
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Vanilla Zero"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Vanilla Zero"), 1);
}

TEST_F(SbaTest, EntersAsACopyWaitsForItsAnswerAndIsNotMoved)
{
    put(players[0], "Test Bear");
    Server_Card *clone = put(players[0], "Test Clone");
    ASSERT_NE(clone, nullptr);
    // The server asks which permanent to copy; until it is answered the 0/0 stays and is not trusted.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Clone"), 1);
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_FALSE(ptUntrustedReason(server.library, clone, game->getSbaState()).isEmpty());
}

TEST_F(SbaTest, EntersAsACopyWithNothingToCopyIsTrustedAndDies)
{
    put(players[0], "Test Clone");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Clone"), 1);
}

TEST_F(SbaTest, EntersWithCountersIsNotZeroZero)
{
    // ETB-COUNTERS: the etbCounter keyword puts its counter on as the card enters, so no 0/0 is reported.
    put(players[0], "Test Walker");
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Walker"), 1);
    EXPECT_EQ(noticesOf(Event_GameLogNotice::SBA_ZERO_TOUGHNESS).size(), 0);
}

TEST_F(SbaTest, HandSetZeroToughnessIsNotMoved)
{
    Server_Card *bear = put(players[0], "Test Bear");
    setPt(players[0], bear, "0/0");
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    const auto notices = noticesOf(Event_GameLogNotice::SBA_ZERO_TOUGHNESS);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_TRUE(QString::fromStdString(notices[0].reason()).contains("by hand"));
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(SbaTest, AutomationOffAutomatesNothing)
{
    delete game;
    game = nullptr;
    startGame(false);
    ASSERT_NE(game, nullptr);
    put(players[0], "Test Vanilla Zero");
    put(players[0], "Test Aura");
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Vanilla Zero"), 1);
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::SBA_ZERO_TOUGHNESS).isEmpty());
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::SBA_UNATTACHED_AURA).isEmpty());
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(SbaTest, LegendRuleAndAuraNoticesComeOnceEach)
{
    put(players[0], "Test Legend");
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::SBA_LEGEND_RULE).isEmpty());
    put(players[0], "Test Legend");
    const auto legend = noticesOf(Event_GameLogNotice::SBA_LEGEND_RULE);
    ASSERT_EQ(legend.size(), 1);
    EXPECT_EQ(legend[0].value(), 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Legend"), 2); // notice only, nothing moves
    Server_Card *aura = put(players[0], "Test Aura");
    ASSERT_NE(aura, nullptr);
    const auto unattached = noticesOf(Event_GameLogNotice::SBA_UNATTACHED_AURA);
    ASSERT_EQ(unattached.size(), 1);
    EXPECT_EQ(unattached[0].card_id(), aura->getId());
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::SBA_LEGEND_RULE).isEmpty()); // not announced again
    say(players[0]);
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::SBA_UNATTACHED_AURA).isEmpty());
}

TEST_F(SbaTest, NoticesAreCappedPerCommandWithOneMore)
{
    for (int i = 0; i < 12; ++i) {
        ASSERT_NE(putQuiet(players[0], "Test Aura"), nullptr);
    }
    say(players[0]);
    const auto notices = noticesOf(Event_GameLogNotice::SBA_UNATTACHED_AURA);
    int named = 0;
    int more = 0;
    int left = 0;
    for (const auto &notice : notices) {
        if (notice.card_id() >= 0) {
            ++named;
        } else {
            ++more;
            left = notice.value();
        }
    }
    EXPECT_EQ(named, SBA_NOTICE_CAP);
    EXPECT_EQ(more, 1);
    EXPECT_EQ(left, 2);
    bool capRecorded = false;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.code == QLatin1String("sba:loop-cap")) {
            capRecorded = true;
            EXPECT_EQ(gap.card, QLatin1String("State-based actions"));
        }
    }
    EXPECT_TRUE(capRecorded) << "the capped state-based actions stay in the gap log";
    say(players[0]); // the two left out are announced next
    const auto rest = noticesOf(Event_GameLogNotice::SBA_UNATTACHED_AURA);
    ASSERT_EQ(rest.size(), 2);
    EXPECT_GE(rest[0].card_id(), 0);
    EXPECT_GE(rest[1].card_id(), 0);
}

} // namespace

TEST_F(SbaTest, PlusAndMinusCountersAnnihilateAndUndoAsOneUnit)
{
    Server_Card *bear = put(players[0], "Test Bear");
    counter(players[0], bear, "+1/+1", 3);
    counter(players[0], bear, "-1/-1", 2);
    EXPECT_EQ(bear->getCounter(100), 1);
    EXPECT_EQ(bear->getCounter(101), 0);

    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    // Both counts come back, and stay: the player took the cancellation back.
    EXPECT_EQ(bear->getCounter(100), 3);
    EXPECT_EQ(bear->getCounter(101), 2);

    // Changing a count makes it happen again.
    counter(players[0], bear, "-1/-1", 3);
    EXPECT_EQ(bear->getCounter(100), 0);
    EXPECT_EQ(bear->getCounter(101), 0);
}

TEST_F(SbaTest, CountersDoNotCancelWithoutAutomation)
{
    delete game;
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear");
    counter(players[0], bear, "+1/+1", 1);
    counter(players[0], bear, "-1/-1", 1);
    EXPECT_EQ(bear->getCounter(100), 1);
    EXPECT_EQ(bear->getCounter(101), 1);
}

TEST_F(SbaTest, KeywordCountersGrantTheirKeywords)
{
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
    for (const char *type : {"flying", "First Strike", "indestructible", "lifelink"}) {
        counter(players[0], bear, type, 1);
    }
    const QStringList keywords = combatKeywordsOf(server.library, bear);
    for (const char *keyword : {"Flying", "First Strike", "Indestructible", "Lifelink"}) {
        EXPECT_TRUE(keywords.contains(keyword)) << keyword;
    }
    counter(players[0], bear, "flying", 0);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
}

/// #4366: a death after a player's command is theirs to undo, and an effect that ended with it goes on its record.
TEST_F(SbaTest, ADeathAfterACommandOwnsTheEndedEffectOnItsRecord)
{
    Server_Card *source = putQuiet(players[0], "Test Warden");
    Server_Card *watched = putQuiet(players[1], "Test Bear");
    ASSERT_NE(source, nullptr);
    ASSERT_NE(watched, nullptr);
    rawCounter(watched, "-1/-1", 2);
    const int effectId = addWatchingEffect(players[0], source, watched);
    ASSERT_TRUE(effectRuns(effectId));

    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(source->getId());
    cmd->set_attribute(AttrTapped);
    cmd->set_attr_value("1");
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_FALSE(effectRuns(effectId));
    ASSERT_TRUE(game->hasResolveHistory());
    const ResolveRecord &sba = game->lastResolveRecord();
    EXPECT_EQ(sba.spellName, QStringLiteral("State-based actions"));
    EXPECT_EQ(sba.casterPlayerId, players[0]->getPlayerId());
    EXPECT_TRUE(game->endedEffectNoted(sba, effectId));

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(effectRuns(effectId));
}

/// #4366: a plain command that drops one of two remembered cards notes the drop on its SBA record, so undo works.
TEST_F(SbaTest, APlainCommandNotesTheCardAnEffectDropsOnTheSbaRecord)
{
    Server_Card *source = putQuiet(players[0], "Test Warden");
    Server_Card *watched = putQuiet(players[1], "Test Bear");
    ASSERT_NE(source, nullptr);
    ASSERT_NE(watched, nullptr);
    rawCounter(watched, "-1/-1", 2);
    const int effectId = addWatchingEffect(players[0], source, QList<Server_Card *>{source, watched});
    ASSERT_TRUE(effectRuns(effectId));

    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(source->getId());
    cmd->set_attribute(AttrTapped);
    cmd->set_attr_value("1");
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_TRUE(effectRuns(effectId));
    ASSERT_TRUE(game->hasResolveHistory());
    const ResolveRecord &sba = game->lastResolveRecord();
    EXPECT_EQ(sba.spellName, QStringLiteral("State-based actions"));
    EXPECT_EQ(sba.casterPlayerId, players[0]->getPlayerId());
    EXPECT_TRUE(sba.undoBlockedBy.isEmpty());
    EXPECT_EQ(sba.droppedObjects.size(), 1);

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_TRUE(effectRuns(effectId));
    int remembered = 0;
    for (const EffectStatic &effect : game->getEffectStatics()) {
        if (effect.id == effectId) {
            remembered = int(effect.remembered.size());
        }
    }
    EXPECT_EQ(remembered, 2);
}

/// #4366: a prompt answer that finishes A's resolve makes A's dying creature and ended effect A's to undo, not B's.
TEST_F(SbaTest, APromptAnswerThatFinishesAResolveGivesTheStateBasedActionToTheCaster)
{
    Server_Card *source = put(players[0], "Test Shrine");
    Server_Card *watched = put(players[0], "Test Bear");
    Server_Card *artifact = put(players[1], "Test Mirror");
    ASSERT_NE(source, nullptr);
    ASSERT_NE(watched, nullptr);
    ASSERT_NE(artifact, nullptr);
    const int effectId = addWatchingEffect(players[0], source, watched);
    ASSERT_NE(putQuietIn(players[1], "Forest", ZoneNames::HAND), nullptr);
    ASSERT_NE(putQuietIn(players[1], "Forest", ZoneNames::HAND), nullptr);
    Server_Card *spell = putQuietIn(players[0], "Test Drain", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(artifact->getId());
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);

    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ASSERT_EQ(send(players[0], resolve), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameCommand answer;
    auto *response = answer.MutableExtension(Command_PromptResponse::ext);
    response->set_prompt_id(game->getPendingResolve()->promptId);
    response->add_option(0);
    ASSERT_EQ(send(players[1], answer), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_FALSE(effectRuns(effectId));
    ASSERT_TRUE(game->hasResolveHistory());
    const ResolveRecord &sba = game->lastResolveRecord();
    EXPECT_EQ(sba.spellName, QStringLiteral("State-based actions"));
    EXPECT_EQ(sba.casterPlayerId, players[0]->getPlayerId());
    EXPECT_TRUE(game->endedEffectNoted(sba, effectId));

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_TRUE(effectRuns(effectId));
}

// Player report: #1226. CR 704.5i: a planeswalker with 0 loyalty goes to its owner's graveyard.
class LoyaltyZeroTest : public SbaTest
{
protected:
    static int loyaltyOf(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
    }

    void undoLast()
    {
        GameCommand undo;
        undo.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(players[0], undo), Response::RespOk);
    }
};

TEST_F(LoyaltyZeroTest, RemovingTheLastLoyaltyCounterPutsItInTheGraveyardAndUndoBringsItBack)
{
    Server_Card *pw = put(players[0], "Test Pyre Walker");
    ASSERT_NE(pw, nullptr);
    EXPECT_EQ(loyaltyOf(pw), 3);
    counter(players[0], pw, "loyalty", 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Pyre Walker"), 1); // still has loyalty
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::LOYALTY_ZERO).isEmpty());
    counter(players[0], pw, "loyalty", 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Pyre Walker"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Pyre Walker"), 1);
    const auto notices = noticesOf(Event_GameLogNotice::LOYALTY_ZERO);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_name(), "Test Pyre Walker");
    ASSERT_TRUE(game->hasResolveHistory());
    EXPECT_EQ(game->lastResolveRecord().steps.size(), 1); // one unit: the move

    undoLast();
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Pyre Walker"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Pyre Walker"), 0);
    say(players[0]); // the server does not take it again
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Pyre Walker"), 1);
}

TEST_F(LoyaltyZeroTest, ASweepCountsLoyaltyLostAnyWay)
{
    // The counter is simply gone (damage and counter removal both end here), not set to 0 by a command.
    Server_Card *pw = put(players[0], "Test Pyre Walker");
    ASSERT_NE(pw, nullptr);
    rawCounter(pw, "loyalty", 0);
    say(players[0]);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Pyre Walker"), 1);
    EXPECT_EQ(noticesOf(Event_GameLogNotice::LOYALTY_ZERO).size(), 1);
}

// #4660: SbaState outlives the command. It names the walker by Server_Card::getSerial(), so a card made later at a freed
// address (a token that left) is never taken for a walker that had loyalty (CR 400.7).
TEST_F(LoyaltyZeroTest, TheLoyaltyAndDamageMemoryNamesCardsBySerial)
{
    Server_Card *pw = put(players[0], "Test Pyre Walker");
    ASSERT_NE(pw, nullptr);
    say(players[0]);
    const SbaState &state = game->getSbaState();
    EXPECT_TRUE(state.loyaltySeen.contains(pw->getSerial()));
    EXPECT_EQ(state.loyaltySeen.size(), 1);
    // A different card, whatever its address, is not a walker that had loyalty.
    EXPECT_FALSE(state.loyaltySeen.contains(pw->getSerial() + 1));
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    say(players[0]);
    EXPECT_TRUE(state.damageSeen.contains(bear->getSerial()));
    EXPECT_FALSE(state.damageSeen.contains(pw->getSerial()));
}

TEST_F(LoyaltyZeroTest, LoyaltyAbilityThatSpendsEverythingStillResolves)
{
    Server_Card *pw = put(players[0], "Test Pyre Walker");
    ASSERT_NE(pw, nullptr);
    const int life = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    GameCommand activate;
    auto *cmd = activate.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(pw->getId());
    cmd->set_ability_index(0);
    ASSERT_EQ(send(players[0], activate), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Pyre Walker"), 0); // swept once the cost was paid
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Pyre Walker"), 1);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(stack.last()->getId());
    ASSERT_EQ(send(players[0], resolve), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), life + 4);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Pyre Walker"), 1); // not moved twice
}

TEST_F(LoyaltyZeroTest, UntrackedAndNonPlaneswalkerCardsAreLeftAlone)
{
    Server_Card *blank = put(players[0], "Test Blank Walker"); // printed no loyalty: none tracked
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(blank, nullptr);
    ASSERT_NE(bear, nullptr);
    say(players[0]);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Blank Walker"), 1);
    counter(players[0], bear, "loyalty", 2);
    counter(players[0], bear, "loyalty", 0); // a creature with a loyalty counter is not a planeswalker
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    counter(players[0], blank, "loyalty", 2); // tracked now, and then lost
    counter(players[0], blank, "loyalty", 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Blank Walker"), 1);
    EXPECT_TRUE(noticesOf(Event_GameLogNotice::LOYALTY_ZERO).size() == 1);
}

TEST_F(LoyaltyZeroTest, FaceDownPlaneswalkerIsNotSweptAndAutomationOffAutomatesNothing)
{
    Server_Card *pw = put(players[0], "Test Pyre Walker");
    ASSERT_NE(pw, nullptr);
    GameCommand flip;
    auto *cmd = flip.MutableExtension(Command_SetCardAttr::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(pw->getId());
    cmd->set_attribute(AttrFaceDown);
    cmd->set_attr_value("1");
    ASSERT_EQ(send(players[0], flip), Response::RespOk);
    ASSERT_TRUE(pw->getFaceDown());
    counter(players[0], pw, "loyalty", 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Pyre Walker"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(LoyaltyZeroTest, AutomationOffLeavesItToThePlayers)
{
    delete game;
    game = nullptr;
    startGame(false);
    ASSERT_NE(game, nullptr);
    Server_Card *pw = put(players[0], "Test Pyre Walker");
    ASSERT_NE(pw, nullptr);
    counter(players[0], pw, "loyalty", 2);
    counter(players[0], pw, "loyalty", 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Pyre Walker"), 1);
    EXPECT_FALSE(game->hasResolveHistory());
}

/// CR 704.5n: Equipment attached to a permanent that isn't a creature, and a Fortification attached to one that isn't
/// a land, becomes unattached and stays on the battlefield.
class IllegalAttachmentTest : public SbaTest
{
};

TEST_F(IllegalAttachmentTest, EquipmentOnANonCreatureBecomesUnattachedAndStays)
{
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *blade = put(players[0], "Test Blade");
    ASSERT_NE(blade, nullptr);
    attach(players[0], blade, forest);
    ASSERT_EQ(blade->getParentCard(), forest);
    say(players[0]);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Blade"), 1);
}

TEST_F(IllegalAttachmentTest, EquipmentOnACreatureStays)
{
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *blade = put(players[0], "Test Blade");
    attach(players[0], blade, bear);
    say(players[0]);
    EXPECT_EQ(blade->getParentCard(), bear);
}

TEST_F(IllegalAttachmentTest, FortificationOnANonLandBecomesUnattachedButOnALandStays)
{
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *wall = put(players[0], "Test Wall");
    attach(players[0], wall, bear);
    say(players[0]);
    EXPECT_EQ(wall->getParentCard(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Wall"), 1);
    attach(players[0], wall, forest);
    say(players[0]);
    EXPECT_EQ(wall->getParentCard(), forest);
}
