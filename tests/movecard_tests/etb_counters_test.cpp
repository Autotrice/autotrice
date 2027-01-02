/** @file etb_counters_test.cpp
 *  @brief Tests for "enters with N counters": fixed and SVar counts, kicker conditions, unknown
 *         values and unreadable conditions left manual, and automation-off. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_buff_store.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_etb_counters.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

extern RNG_Abstract *rng; // provided by movecard_rng

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"fixed", "Name:Test Fixed\nManaCost:2\nTypes:Creature Golem\nPT:0/0\nK:etbCounter:P1P1:2\n"},
    {"oil", "Name:Test Oil\nManaCost:2\nTypes:Artifact\nK:etbCounter:OIL:3:no Condition:It enters with oil.\n"},
    {"count", "Name:Test Count\nManaCost:2\nTypes:Creature Hydra\nPT:0/0\nK:etbCounter:P1P1:X\n"
              "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"xpaid", "Name:Test XPaid\nManaCost:X\nTypes:Creature Hydra\nPT:0/0\nK:etbCounter:P1P1:X\n"
              "SVar:X:Count$xPaid\n"},
    {"kicker", "Name:Test Kicker\nManaCost:2\nTypes:Creature Elf\nPT:1/1\nK:Kicker:3\n"
               "K:etbCounter:P1P1:2:CheckSVar$ WasKicked:If kicked, it enters with two +1/+1 counters.\n"
               "SVar:WasKicked:Count$Kicked.1.0\n"},
    {"timeskicked", "Name:Test Times Kicked\nManaCost:2\nTypes:Creature Elf\nPT:1/1\nK:Multikicker:1\n"
                    "K:etbCounter:P1P1:X\nSVar:X:Count$TimesKicked\n"},
    {"revolt", "Name:Test Revolt\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
               "K:etbCounter:P1P1:1:Revolt$ True:Revolt - it enters with a counter.\n"},
    {"revolt2", "Name:Test Revolt Two\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
                "K:etbCounter:P1P1:1:Revolt$ True:Revolt - counter.\n"},
    {"adamant", "Name:Test Adamant\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
                "K:etbCounter:P1P1:1:Adamant$ Red:Adamant counter.\n"},
    {"castby", "Name:Test CastBy\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
               "K:etbCounter:P1P1:2:ValidCard$ Card.Self+wasCastByYou:If you cast it, two counters.\n"},
    {"hand", "Name:Test Hand\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
             "K:etbCounter:P1P1:2:CheckSVar$ FromHand:If cast from hand, two counters.\n"
             "SVar:FromHand:Count$wasCastFromYourHandByYou.1.0\n"},
    {"notHand", "Name:Test NotHand\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
                "K:etbCounter:P1P1:2:ValidCard$ Card.Self+!wasCastFromYourHandByYou:Not from hand.\n"},
    {"present", "Name:Test Present\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
                "K:etbCounter:P1P1:1:IsPresent$ Creature.YouCtrl:If you control a creature.\n"},
    {"fromcount", "Name:Test FromCount\nManaCost:2\nTypes:Creature Elf\nPT:0/0\n"
                  "K:etbCounter:P1P1:X:no Condition:Counters.\n"
                  "SVar:X:Count$wasCastFromYourHandByYou.3.1\n"},
    {"bannerman", "Name:Test Banner Bear\nManaCost:2\nTypes:Artifact Creature Shapeshifter\nPT:2/1\n"
                  "K:ETBReplacement:Other:AddExtraCounter:Mandatory:Battlefield:Creature.Other+YouCtrl\n"
                  "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | "
                  "CounterNum$ 1\n"},
    {"font", "Name:Test Font\nManaCost:1 W\nTypes:Legendary Creature Angel\nPT:2/2\nK:Flying\n"
             "K:ETBReplacement:Other:AddExtraCounter:Mandatory:Battlefield:Creature.Angel+YouCtrl+Other\n"
             "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | "
             "CounterNum$ X | SpellDescription$ Each other Angel you control enters with an additional +1/+1 counter "
             "on it for each Angel you already control.\n"
             "SVar:X:Count$Valid Angel.YouCtrl\n"},
    {"weaver", "Name:Test Weaver\nManaCost:1 G G\nTypes:Legendary Creature Elf\nPT:2/1\n"
               "K:ETBReplacement:Other:AddExtraCounter:Mandatory:Battlefield:Creature.Other+YouCtrl\n"
               "SVar:AddExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | "
               "CounterNum$ X | SpellDescription$ Counters equal to CARDNAME's toughness.\n"
               "SVar:X:Count$CardToughness\n"},
    {"angel", "Name:Test Angel\nManaCost:4 W\nTypes:Creature Angel\nPT:4/4\n"},
    {"minusone", "Name:Test Minus Stone\nManaCost:3\nTypes:Enchantment\n"
                 "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
                 "ValidCounterType$ P1P1 | ReplaceWith$ Rep\n"
                 "SVar:Rep:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
                 "SVar:X:ReplaceCount$CounterNum/Minus.1\n"},
    {"big", "Name:Test Big\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"backupfly", "Name:Test Backup Fly\nManaCost:2\nTypes:Creature Bird\nPT:1/1\nK:Backup:1:BackupAbility\n"
                  "SVar:BackupAbility:DB$ Animate | Keywords$ Flying\n"},
    {"backuppump", "Name:Test Backup Pump\nManaCost:2\nTypes:Creature Bird\nPT:1/1\nK:Backup:1:BackupAbility\n"
                   "SVar:BackupAbility:DB$ Pump | KW$ Flying\n"},
    {"backuptrig", "Name:Test Backup Trigger\nManaCost:2\nTypes:Creature Bird\nPT:1/1\nK:Backup:1:BackupAbility\n"
                   "SVar:BackupAbility:DB$ Animate | Triggers$ DmgGain\n"
                   "SVar:DmgGain:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True "
                   "| TriggerZones$ Battlefield | Execute$ TrigLife | TriggerDescription$ Whenever this creature deals "
                   "combat damage to a player, gain 1 life.\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear",
                             "Test Fixed",
                             "Test Oil",
                             "Test Count",
                             "Test XPaid",
                             "Test Kicker",
                             "Test Times Kicked",
                             "Test Revolt",
                             "Test Adamant",
                             "Test Revolt Two",
                             "Test CastBy",
                             "Test Hand",
                             "Test NotHand",
                             "Test Present",
                             "Test FromCount",
                             "Test Banner Bear",
                             "Test Font",
                             "Test Weaver",
                             "Test Angel",
                             "Test Angel",
                             "Test Angel",
                             "Test Angel",
                             "Test Minus Stone",
                             "Test Big",
                             "Test Backup Fly",
                             "Test Backup Pump",
                             "Test Backup Trigger",
                             "Greenwheel Liberator",
                             "Ascendant Packleader",
                             "Myojin of Blooming Dawn",
                             "Ardenvale Paladin",
                             "Glinting Creeper",
                             "Freestrider Commando",
                             "Archpriest of Shadows"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EtbCountersTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    ResponseContainer rc{0};

    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
        startGame();
    }

    void startGame(bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .automate = automate}, rc);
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

    Server_Card *castFrom(Server_Player *player, Server_Card *card, const char *fromZone);

    /// Sets @p player's mana pool to @p wubrgc (the w, u, b, r, g, c counters).
    void setPool(Server_Player *player, std::initializer_list<int> wubrgc)
    {
        game->turn().setActivePhase(3); // transition before filling pool so step change doesn't clear it
        const char *names[] = {"w", "u", "b", "r", "g", "x"};
        int i = 0;
        for (int value : wubrgc) {
            for (Server_Counter *c : player->getCounters()) {
                if (c->getName() == QLatin1String(names[i])) {
                    (void)c->setCount(value); // false when unchanged; the test only needs the value set
                }
            }
            ++i;
        }
    }

    /// Pays the cost of @p spell on the stack with exactly @p wubrgc from the pool (Command_PayCost).
    Response::ResponseCode payCost(Server_Player *player, const Server_Card *spell, std::initializer_list<int> wubrgc)
    {
        game->turn().setActivePhase(3); // first main phase: the automated cast step checks sorcery timing
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PayCost::ext);
        cmd->set_card_id(spell->getId());
        const QList<int> p(wubrgc);
        auto *m = cmd->mutable_payment();
        m->set_w(p[0]);
        m->set_u(p[1]);
        m->set_b(p[2]);
        m->set_r(p[3]);
        m->set_g(p[4]);
        m->set_c(p[5]);
        return send(player, command);
    }

    Response::ResponseCode undoMana(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(player, command);
    }

    /// Hand -> stack, paid from @p wubrgc, then -> battlefield.
    Server_Card *castPaid(Server_Player *player, Server_Card *card, std::initializer_list<int> wubrgc)
    {
        Server_Card *inHand =
            card->getZone()->getName() == QLatin1String(ZoneNames::HAND) ? card : move(player, card, ZoneNames::HAND);
        Server_Card *onStack = inHand ? move(player, inHand, ZoneNames::STACK) : nullptr;
        if (!onStack) {
            return nullptr;
        }
        setPool(player, wubrgc);
        const Response::ResponseCode paid = payCost(player, onStack, wubrgc);
        EXPECT_EQ(paid, Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        if (paid != Response::RespOk && re) {
            for (const std::string &issue : re->issues()) {
                ADD_FAILURE() << issue;
            }
        }
        return move(player, onStack, ZoneNames::TABLE);
    }

    /// Adds a real Forge script (relative to the cardsfolder) to the library; skips the test when unset.
    void loadReal(const char *rel)
    {
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
        server.library.addScript(rel, QString::fromUtf8(file.readAll()));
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

TEST_F(EtbCountersTest, FixedCountEntersWithCounters)
{
    Server_Card *golem = put(players[0], "Test Fixed");
    ASSERT_NE(golem, nullptr);
    EXPECT_EQ(golem->getCounter(golem->counterIdForType("P1P1")), 2);
    EXPECT_EQ(golem->getPT(), QString("2/2")); // 0/0 plus two counters: it does not die
    Server_Card *oil = put(players[0], "Test Oil");
    ASSERT_NE(oil, nullptr);
    EXPECT_EQ(oil->getCounter(oil->counterIdForType("OIL")), 3);
}

TEST_F(EtbCountersTest, SVarCountDoesNotCountTheEnteringCard)
{
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *hydra = put(players[0], "Test Count");
    ASSERT_NE(hydra, nullptr);
    EXPECT_EQ(hydra->getCounter(hydra->counterIdForType("P1P1")), 2); // the two bears, not itself
}

TEST_F(EtbCountersTest, UnknownXPaidPutsNoCountersOn)
{
    Server_Card *hydra = put(players[0], "Test XPaid"); // put by hand: no X was charged
    ASSERT_NE(hydra, nullptr);
    EXPECT_EQ(hydra->getCounter(hydra->counterIdForType("P1P1")), 0);
}

TEST_F(EtbCountersTest, KickedConditionNeedsARecordedKick)
{
    Server_Card *unknown = put(players[0], "Test Kicker"); // a manual cast: the kick count is unknown
    ASSERT_NE(unknown, nullptr);
    EXPECT_EQ(unknown->getCounter(unknown->counterIdForType("P1P1")), 0);
    unknown->setKickerPaid(1, false);
    // The same card kicked once, moved again from hand: counters come with it.
    Server_Card *inHand = move(players[0], unknown, ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    inHand->setKickerPaid(1, false);
    Server_Card *kicked = move(players[0], inHand, ZoneNames::TABLE);
    ASSERT_NE(kicked, nullptr);
    EXPECT_EQ(kicked->getCounter(kicked->counterIdForType("P1P1")), 2);
    Server_Card *back = move(players[0], kicked, ZoneNames::HAND);
    ASSERT_NE(back, nullptr);
    back->setKickerPaid(0, false);
    Server_Card *unkicked = move(players[0], back, ZoneNames::TABLE);
    ASSERT_NE(unkicked, nullptr);
    EXPECT_EQ(unkicked->getCounter(unkicked->counterIdForType("P1P1")), 0);
}

TEST_F(EtbCountersTest, TimesKickedCountsEachKick)
{
    Server_Card *elf = put(players[0], "Test Times Kicked");
    ASSERT_NE(elf, nullptr);
    Server_Card *inHand = move(players[0], elf, ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    inHand->setKickerPaid(3, false);
    Server_Card *kicked = move(players[0], inHand, ZoneNames::TABLE);
    ASSERT_NE(kicked, nullptr);
    EXPECT_EQ(kicked->getCounter(kicked->counterIdForType("P1P1")), 3);
}

TEST_F(EtbCountersTest, AdamantNeedsThreeOfTheColourAndAManualCastStaysManual)
{
    Server_Card *elf = put(players[0], "Test Adamant"); // not cast: nothing was spent
    ASSERT_NE(elf, nullptr);
    EXPECT_EQ(elf->getCounter(elf->counterIdForType("P1P1")), 0);
    Server_Card *manual = castFrom(players[0], elf, ZoneNames::HAND); // cast without the server charging it
    ASSERT_NE(manual, nullptr);
    EXPECT_TRUE(manual->getManaSpent().isEmpty());
    EXPECT_EQ(manual->getCounter(manual->counterIdForType("P1P1")), 0);
    Server_Card *red = castPaid(players[0], manual, {0, 0, 0, 2, 0, 0});
    ASSERT_NE(red, nullptr);
    EXPECT_EQ(red->getManaSpent(), QList<int>({0, 0, 0, 2, 0, 0}));
    EXPECT_EQ(red->getCounter(red->counterIdForType("P1P1")), 0) << "two red is not three";
}

/// Hand -> stack -> battlefield, as a cast that resolves.
Server_Card *EtbCountersTest::castFrom(Server_Player *player, Server_Card *card, const char *fromZone)
{
    Server_Card *src = card;
    if (card->getZone()->getName() != fromZone) {
        src = move(player, card, fromZone);
    }
    Server_Card *onStack = src ? move(player, src, ZoneNames::STACK) : nullptr;
    Server_Card *r = onStack ? move(player, onStack, ZoneNames::TABLE) : nullptr;
    return r;
}

TEST_F(EtbCountersTest, WasCastConditionNeedsACast)
{
    Server_Card *direct = put(players[0], "Test CastBy"); // not cast: put onto the battlefield
    ASSERT_NE(direct, nullptr);
    EXPECT_EQ(direct->getCounter(direct->counterIdForType("P1P1")), 0);
    Server_Card *inHand = move(players[0], direct, ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    Server_Card *cast = castFrom(players[0], inHand, ZoneNames::HAND);
    ASSERT_NE(cast, nullptr);
    EXPECT_EQ(cast->getCounter(cast->counterIdForType("P1P1")), 2);
    EXPECT_EQ(cast->getEnteredCastFrom(), QString(ZoneNames::HAND));
    // Leaving the battlefield forgets it; undo-style snapshots carry it.
    const CardRulesState snap = cast->snapshotRules();
    Server_Card *back = move(players[0], cast, ZoneNames::HAND);
    ASSERT_NE(back, nullptr);
    EXPECT_TRUE(back->getEnteredCastFrom().isEmpty());
    back->restoreRules(snap);
    EXPECT_EQ(back->getEnteredCastFrom(), QString(ZoneNames::HAND));
}

TEST_F(EtbCountersTest, CastFromHandCountAndNegatedProp)
{
    Server_Card *hand = castFrom(players[0], put(players[0], "Test Hand"), ZoneNames::HAND);
    ASSERT_NE(hand, nullptr);
    EXPECT_EQ(hand->getCounter(hand->counterIdForType("P1P1")), 2);
    Server_Card *grave = castFrom(players[0], hand, ZoneNames::GRAVE);
    ASSERT_NE(grave, nullptr);
    EXPECT_EQ(grave->getCounter(grave->counterIdForType("P1P1")), 0);
    Server_Card *notHand = castFrom(players[0], put(players[0], "Test NotHand"), ZoneNames::GRAVE);
    ASSERT_NE(notHand, nullptr);
    EXPECT_EQ(notHand->getCounter(notHand->counterIdForType("P1P1")), 2);
    Server_Card *notHand2 = castFrom(players[0], notHand, ZoneNames::HAND);
    ASSERT_NE(notHand2, nullptr);
    EXPECT_EQ(notHand2->getCounter(notHand2->counterIdForType("P1P1")), 0);
    Server_Card *count = castFrom(players[0], put(players[0], "Test FromCount"), ZoneNames::HAND);
    ASSERT_NE(count, nullptr);
    EXPECT_EQ(count->getCounter(count->counterIdForType("P1P1")), 3);
}

TEST_F(EtbCountersTest, RevoltNeedsAPermanentToHaveLeft)
{
    Server_Card *none = put(players[0], "Test Revolt");
    ASSERT_NE(none, nullptr);
    EXPECT_EQ(none->getCounter(none->counterIdForType("P1P1")), 0);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(move(players[0], bear, ZoneNames::GRAVE), nullptr);
    Server_Card *two = put(players[0], "Test Revolt Two");
    ASSERT_NE(two, nullptr);
    EXPECT_EQ(two->getCounter(two->counterIdForType("P1P1")), 1); // the Bear left the battlefield this turn
    Server_Card *elf = two;
    ASSERT_NE(elf, nullptr);
    EXPECT_EQ(elf->getCounter(elf->counterIdForType("P1P1")), 1);
}

TEST_F(EtbCountersTest, IsPresentConditionLooksAtTheBoardBeforeItEnters)
{
    Server_Card *alone = put(players[0], "Test Present");
    ASSERT_NE(alone, nullptr);
    EXPECT_EQ(alone->getCounter(alone->counterIdForType("P1P1")), 0); // it doesn't count itself
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *second = castFrom(players[0], alone, ZoneNames::HAND);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(second->getCounter(second->counterIdForType("P1P1")), 1);
}

TEST_F(EtbCountersTest, RealRevoltCard)
{
    loadReal("g/greenwheel_liberator.txt");
    if (IsSkipped()) {
        return;
    }
    Server_Card *plain = put(players[0], "Greenwheel Liberator");
    ASSERT_NE(plain, nullptr);
    EXPECT_EQ(plain->getCounter(plain->counterIdForType("P1P1")), 0); // nothing has left this turn
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(move(players[0], bear, ZoneNames::GRAVE), nullptr);
    Server_Card *inHand = move(players[0], plain, ZoneNames::HAND); // it left too, but it is the one entering next
    ASSERT_NE(inHand, nullptr);
    Server_Card *back = move(players[0], inHand, ZoneNames::TABLE);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getCounter(back->counterIdForType("P1P1")), 2);
}

TEST_F(EtbCountersTest, RealIsPresentCard)
{
    loadReal("a/ascendant_packleader.txt");
    if (IsSkipped()) {
        return;
    }
    Server_Card *alone = put(players[0], "Ascendant Packleader");
    ASSERT_NE(alone, nullptr);
    EXPECT_EQ(alone->getCounter(alone->counterIdForType("P1P1")), 0);
    ASSERT_NE(put(players[0], "Test Big"), nullptr); // mana value 4
    Server_Card *inHand = move(players[0], alone, ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    Server_Card *again = move(players[0], inHand, ZoneNames::TABLE);
    ASSERT_NE(again, nullptr);
    EXPECT_EQ(again->getCounter(again->counterIdForType("P1P1")), 1);
}

TEST_F(EtbCountersTest, RealCastFromHandCard)
{
    loadReal("m/myojin_of_blooming_dawn.txt");
    if (IsSkipped()) {
        return;
    }
    Server_Card *direct = put(players[0], "Myojin of Blooming Dawn"); // not cast
    ASSERT_NE(direct, nullptr);
    EXPECT_EQ(direct->getCounter(direct->counterIdForType("Indestructible")), 0);
    Server_Card *cast = castFrom(players[0], direct, ZoneNames::HAND);
    ASSERT_NE(cast, nullptr);
    EXPECT_EQ(cast->getCounter(cast->counterIdForType("Indestructible")), 1);
    Server_Card *fromGrave = castFrom(players[0], cast, ZoneNames::GRAVE);
    ASSERT_NE(fromGrave, nullptr);
    EXPECT_EQ(fromGrave->getCounter(fromGrave->counterIdForType("Indestructible")), 0);
}

TEST_F(EtbCountersTest, AutomationOffAutomatesNothing)
{
    delete game;
    game = nullptr;
    startGame(false);
    Server_Card *golem = put(players[0], "Test Fixed");
    ASSERT_NE(golem, nullptr);
    EXPECT_EQ(golem->getCounter(golem->counterIdForType("P1P1")), 0);
}

TEST_F(EtbCountersTest, RealAdamantCardPaidAndUndone)
{
    loadReal("a/ardenvale_paladin.txt");
    if (IsSkipped()) {
        return;
    }
    Server_Card *direct = put(players[0], "Ardenvale Paladin"); // put onto the battlefield: not cast
    ASSERT_NE(direct, nullptr);
    EXPECT_EQ(direct->getCounter(direct->counterIdForType("P1P1")), 0);
    Server_Card *inHand = move(players[0], direct, ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    Server_Card *onStack = move(players[0], inHand, ZoneNames::STACK);
    ASSERT_NE(onStack, nullptr);
    setPool(players[0], {4, 0, 0, 0, 0, 0});
    ASSERT_EQ(payCost(players[0], onStack, {4, 0, 0, 0, 0, 0}), Response::RespOk);
    EXPECT_EQ(onStack->getManaSpent(), QList<int>({4, 0, 0, 0, 0, 0}));
    // Undoing the payment forgets what was spent: resolving now is a manual cast and stays manual.
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_TRUE(onStack->getManaSpent().isEmpty());
    Server_Card *unpaid = move(players[0], onStack, ZoneNames::TABLE);
    ASSERT_NE(unpaid, nullptr);
    EXPECT_EQ(unpaid->getCounter(unpaid->counterIdForType("P1P1")), 0);
    // Paid with four white: Adamant holds.
    Server_Card *adamant = castPaid(players[0], unpaid, {4, 0, 0, 0, 0, 0});
    ASSERT_NE(adamant, nullptr);
    EXPECT_EQ(adamant->getCounter(adamant->counterIdForType("P1P1")), 1);
    // Paid with one white and three colourless: it does not.
    Server_Card *plain = castPaid(players[0], adamant, {1, 0, 0, 0, 0, 3});
    ASSERT_NE(plain, nullptr);
    EXPECT_EQ(plain->getCounter(plain->counterIdForType("P1P1")), 0);
    // Leaving the battlefield forgets the mana spent.
    Server_Card *gone = move(players[0], plain, ZoneNames::GRAVE);
    ASSERT_NE(gone, nullptr);
    EXPECT_TRUE(gone->getManaSpent().isEmpty());
}

TEST_F(EtbCountersTest, RealConvergeCardCountsColoursSpent)
{
    loadReal("g/glinting_creeper.txt");
    if (IsSkipped()) {
        return;
    }
    Server_Card *direct = put(players[0], "Glinting Creeper"); // not cast: no colours were spent
    ASSERT_NE(direct, nullptr);
    EXPECT_EQ(direct->getCounter(direct->counterIdForType("P1P1")), 0);
    Server_Card *cast = castPaid(players[0], direct, {1, 1, 0, 0, 1, 2}); // white, blue, green
    ASSERT_NE(cast, nullptr);
    EXPECT_EQ(cast->getManaSpent(), QList<int>({1, 1, 0, 0, 1, 2}));
    EXPECT_EQ(cast->getCounter(cast->counterIdForType("P1P1")), 6);
}

TEST_F(EtbCountersTest, RealNoManaSpentCard)
{
    loadReal("f/freestrider_commando.txt");
    if (IsSkipped()) {
        return;
    }
    Server_Card *direct = put(players[0], "Freestrider Commando"); // it wasn't cast
    ASSERT_NE(direct, nullptr);
    EXPECT_EQ(direct->getCounter(direct->counterIdForType("P1P1")), 2);
    Server_Card *manual = castFrom(players[0], direct, ZoneNames::HAND); // spent is unknown: manual
    ASSERT_NE(manual, nullptr);
    EXPECT_EQ(manual->getCounter(manual->counterIdForType("P1P1")), 0);
    Server_Card *paid = castPaid(players[0], manual, {0, 0, 0, 0, 1, 2}); // mana was spent
    ASSERT_NE(paid, nullptr);
    EXPECT_EQ(paid->getCounter(paid->counterIdForType("P1P1")), 0);
}

TEST_F(EtbCountersTest, EtbOtherCounterAddsExtraCounterSkipsPhasedAndBatchAndHonoursZeroReplacement)
{
    Server_Card *banner = put(players[0], "Test Banner Bear");
    ASSERT_NE(banner, nullptr);
    EXPECT_EQ(banner->getCounter(banner->counterIdForType("P1P1")), 0);

    Server_Card *bear1 = put(players[0], "Test Bear");
    ASSERT_NE(bear1, nullptr);
    EXPECT_EQ(bear1->getCounter(bear1->counterIdForType("P1P1")), 1);

    // A replacement reducing added +1/+1 counters by 1 lowers the extra counter to 0 (no counter added).
    Server_Card *minus = put(players[0], "Test Minus Stone");
    ASSERT_NE(minus, nullptr);
    Server_Card *bear2 = put(players[0], "Test Bear");
    ASSERT_NE(bear2, nullptr);
    EXPECT_EQ(bear2->getCounter(bear2->counterIdForType("P1P1")), 0);
    move(players[0], minus, ZoneNames::GRAVE);

    // Phased-out permanents do not grant ETBReplacement:Other counters.
    banner->setPhasedOut(true);
    Server_Card *bear3 = put(players[0], "Test Bear");
    ASSERT_NE(bear3, nullptr);
    EXPECT_EQ(bear3->getCounter(bear3->counterIdForType("P1P1")), 0);
    banner->setPhasedOut(false);

    // Simultaneous entry in the same batch: an entering Banner Bear does not buff a creature entering with it.
    Server_Card *bannerInHand = nullptr;
    Server_Card *bearInHand = nullptr;
    for (int idx = 0; idx < 2; ++idx) {
        const QString targetName = idx == 0 ? QStringLiteral("Test Banner Bear") : QStringLiteral("Test Bear");
        Server_CardZone *deck = zone(players[1], ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == targetName) {
                const QList<Server_Card *> before = zone(players[1], ZoneNames::HAND)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(players[1]->moveCard(ges, deck, {&cardMove}, zone(players[1], ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                for (Server_Card *moved : zone(players[1], ZoneNames::HAND)->getCards()) {
                    if (!before.contains(moved)) {
                        (idx == 0 ? bannerInHand : bearInHand) = moved;
                    }
                }
                break;
            }
        }
    }
    ASSERT_NE(bannerInHand, nullptr);
    ASSERT_NE(bearInHand, nullptr);
    GameCommand batchMove;
    auto *mv = batchMove.MutableExtension(Command_MoveCard::ext);
    mv->set_start_player_id(players[1]->getPlayerId());
    mv->set_start_zone(ZoneNames::HAND);
    mv->set_target_player_id(players[1]->getPlayerId());
    mv->set_target_zone(ZoneNames::TABLE);
    mv->set_x(0);
    mv->set_y(0);
    mv->mutable_cards_to_move()->add_card()->set_card_id(bannerInHand->getId());
    mv->mutable_cards_to_move()->add_card()->set_card_id(bearInHand->getId());
    const QList<Server_Card *> beforeTable = zone(players[1], ZoneNames::TABLE)->getCards();
    ASSERT_EQ(send(players[1], batchMove), Response::RespOk);
    for (Server_Card *entered : zone(players[1], ZoneNames::TABLE)->getCards()) {
        if (!beforeTable.contains(entered)) {
            EXPECT_EQ(entered->getCounter(entered->counterIdForType("P1P1")), 0);
        }
    }
}

// Giada, Font of Hope counts the Angels that were there before the new one.
TEST_F(EtbCountersTest, AnExtraCounterForEachAngelAlreadyThere)
{
    const auto counters = [](const Server_Card *card) { return card->getCounter(card->counterIdForType("P1P1")); };
    Server_Card *before = put(players[0], "Test Angel");
    ASSERT_NE(before, nullptr);
    EXPECT_EQ(counters(before), 0);
    Server_Card *font = put(players[0], "Test Font");
    ASSERT_NE(font, nullptr);
    EXPECT_EQ(counters(font), 0);

    Server_Card *third = put(players[0], "Test Angel");
    ASSERT_NE(third, nullptr);
    EXPECT_EQ(counters(third), 2);
    EXPECT_EQ(third->getPT(), QString("6/6"));
    Server_Card *fourth = put(players[0], "Test Angel");
    ASSERT_NE(fourth, nullptr);
    EXPECT_EQ(counters(fourth), 3);
    EXPECT_EQ(counters(third), 2);

    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(counters(bear), 0);
    Server_Card *theirs = put(players[1], "Test Angel");
    ASSERT_NE(theirs, nullptr);
    EXPECT_EQ(counters(theirs), 0);
}

TEST_F(EtbCountersTest, AngelsEnteringTogetherDoNotCountEachOther)
{
    ASSERT_NE(put(players[0], "Test Font"), nullptr);
    for (int found = 0; found < 2; ++found) {
        Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
        int position = 0;
        while (position < deck->getCards().size() &&
               deck->getCards()[position]->getName() != QLatin1String("Test Angel")) {
            ++position;
        }
        CardToMove cardMove;
        cardMove.set_card_id(position);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, deck, {&cardMove}, zone(players[0], ZoneNames::HAND), 0, 0),
                  Response::RespOk);
    }
    GameCommand together;
    auto *mv = together.MutableExtension(Command_MoveCard::ext);
    mv->set_start_player_id(players[0]->getPlayerId());
    mv->set_start_zone(ZoneNames::HAND);
    mv->set_target_player_id(players[0]->getPlayerId());
    mv->set_target_zone(ZoneNames::TABLE);
    mv->set_x(0);
    mv->set_y(0);
    int moved = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == QLatin1String("Test Angel") && moved < 2) {
            mv->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
            ++moved;
        }
    }
    ASSERT_EQ(moved, 2);
    ASSERT_EQ(send(players[0], together), Response::RespOk);
    int angels = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Angel")) {
            ++angels;
            EXPECT_EQ(card->getCounter(card->counterIdForType("P1P1")), 1);
        }
    }
    EXPECT_EQ(angels, 2);
}

TEST_F(EtbCountersTest, ExtraCountersReadTheToughnessOfThePermanentWithTheLine)
{
    Server_Card *weaver = put(players[0], "Test Weaver");
    ASSERT_NE(weaver, nullptr);
    Server_Card *big = put(players[0], "Test Big"); // 4/4: its own toughness is not what counts
    ASSERT_NE(big, nullptr);
    EXPECT_EQ(big->getCounter(big->counterIdForType("P1P1")), 1);
    ASSERT_EQ(weaver->getPT(), QString("2/1"));
    GameEventStorage ges;
    effecthandlers::addCounters(ges, players[0], zone(players[0], ZoneNames::TABLE), weaver, QStringLiteral("P1P1"), 2,
                                {});
    say(players[0]); // the command works out the new power and toughness
    ASSERT_EQ(weaver->getPT(), QString("4/3"));
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 3);
}

// The line changes other permanents only, so lethal damage is still worked out for the creature that has it.
TEST_F(EtbCountersTest, ACreatureThatGivesExtraCountersHasATrustedToughness)
{
    Server_Card *font = put(players[0], "Test Font");
    ASSERT_NE(font, nullptr);
    EXPECT_EQ(ptUntrustedReason(server.library, font, game->getSbaState()), QString());
}

TEST_F(EtbCountersTest, BackupGivesTheTargetCountersAndGrantsTheAbilitiesUntilEndOfTurn)
{
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *bird = put(players[0], "Test Backup Fly");
    ASSERT_NE(bird, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->enterBackup);
    ASSERT_EQ(pending->spec.options.size(), 2);
    EXPECT_EQ(pending->spec.options[0].label, QString("Test Backup Fly")); // the source first
    EXPECT_EQ(pending->spec.options[1].label, QString("Test Bear"));
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 1);
    EXPECT_EQ(bear->getPT(), QString("3/3"));
    EXPECT_EQ(bird->getCounter(bird->counterIdForType("P1P1")), 0);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Flying"));
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 1);
    // One undo takes back the counter and the granted keyword.
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 0);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
}

TEST_F(EtbCountersTest, BackupOnTheOnlyCreatureTargetsItselfAndOnlyAddsCounters)
{
    Server_Card *bird = put(players[0], "Test Backup Fly");
    ASSERT_NE(bird, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr); // no choice to make
    EXPECT_EQ(bird->getCounter(bird->counterIdForType("P1P1")), 1);
    EXPECT_FALSE(combatKeywordsOf(server.library, bird).contains("Flying"));
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
}

TEST_F(EtbCountersTest, BackupCanTargetAnOpponentsCreature)
{
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(put(players[0], "Test Backup Fly"), nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 2); // the source, then the opponent's bear
    EXPECT_EQ(pending->spec.options[1].label, QString("Test Bear"));
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 1);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Flying"));
}

// CR 702.165a: Backup targets "target creature", any creature on the battlefield. Card ids are per player, so a
// creature of each player with the same id is two creatures, and both may be targeted.
TEST_F(EtbCountersTest, BackupOffersCreaturesOfDifferentPlayersThatShareACardId)
{
    Server_Card *ownBear = put(players[0], "Test Bear");
    ASSERT_NE(ownBear, nullptr);
    Server_Card *theirBear = put(players[1], "Test Bear");
    ASSERT_NE(theirBear, nullptr);
    if (theirBear->getId() != ownBear->getId()) {
        for (const Server_Card *other : zone(players[1], ZoneNames::TABLE)->getCards()) {
            ASSERT_NE(other->getId(), ownBear->getId());
        }
        theirBear->setId(ownBear->getId());
    }
    ASSERT_EQ(theirBear->getId(), ownBear->getId());
    Server_Card *bird = put(players[0], "Test Backup Fly");
    ASSERT_NE(bird, nullptr);
    ASSERT_NE(bird->getId(), ownBear->getId());
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 3); // the source, its controller's bear, then the opponent's bear
    EXPECT_EQ(pending->spec.options[0].label, QString("Test Backup Fly"));
    EXPECT_EQ(pending->spec.options[1].label, QString("Test Bear"));
    EXPECT_EQ(pending->spec.options[2].label, QString("Test Bear"));
    ASSERT_EQ(answer(players[0], {2}), Response::RespOk);
    EXPECT_EQ(theirBear->getCounter(theirBear->counterIdForType("P1P1")), 1);
    EXPECT_EQ(ownBear->getCounter(ownBear->counterIdForType("P1P1")), 0);
    EXPECT_TRUE(combatKeywordsOf(server.library, theirBear).contains("Flying"));
}

TEST_F(EtbCountersTest, BackupGrantsTheSVarTrigger)
{
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    ASSERT_NE(put(players[0], "Test Backup Trigger"), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 1);
    EXPECT_EQ(game->buffs().getEotBuffs().first().addTriggers, QStringList{"DmgGain"});
}

TEST_F(EtbCountersTest, BackupWithAnUngrantableSVarStaysManualWithAReason)
{
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(put(players[0], "Test Backup Pump"), nullptr); // DB$ Pump is not an Animate
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 0);
    bool seen = false;
    for (const Event_GameLogNotice &notice : noticesOf(Event_GameLogNotice::RESOLVE_REFUSED)) {
        seen = seen || QString::fromStdString(notice.reason()).contains("Backup");
    }
    EXPECT_TRUE(seen);
}

TEST_F(EtbCountersTest, BackupAutomationOffLeavesItManual)
{
    delete game;
    game = nullptr;
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(put(players[0], "Test Backup Fly"), nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 0);
}

TEST_F(EtbCountersTest, RealBackupCardGrantsItsAbilities)
{
    loadReal("a/archpriest_of_shadows.txt");
    if (IsSkipped()) {
        return;
    }
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(put(players[0], "Archpriest of Shadows"), nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("P1P1")), 1);
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 1);
    EXPECT_TRUE(game->buffs().getEotBuffs().first().addKeywords.contains("Deathtouch"));
    EXPECT_EQ(game->buffs().getEotBuffs().first().addTriggers, QStringList{"DamageTrig"});
}

TEST_F(EtbCountersTest, CreateTokensMakesTokensAndRecordsOneUndoStep)
{
    rules::TokenAppearance look;
    look.name = "Test Soldier";
    look.pt = "1/1";
    look.types = "Creature Soldier";
    look.row = 0;
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    const int before = table->getCards().size();
    QList<ResolveUndoStep> steps;
    GameEventStorage ges;
    const QList<Server_Card *> made = effecthandlers::createTokens(ges, players[0], table, look, QString(), 3, &steps);
    ASSERT_EQ(made.size(), 3);
    EXPECT_EQ(table->getCards().size(), before + 3);
    for (Server_Card *token : made) {
        EXPECT_EQ(token->getName(), QString("Test Soldier"));
        EXPECT_EQ(token->getPT(), QString("1/1"));
    }
    ASSERT_EQ(steps.size(), 1);
    EXPECT_EQ(steps[0].kind, ResolveUndoStep::CreateTokens);
    EXPECT_EQ(steps[0].playerId, players[0]->getPlayerId());
    ASSERT_EQ(steps[0].createdTokenIds.size(), 3);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(steps[0].createdTokenIds[i], made[i]->getId());
    }
}

TEST_F(EtbCountersTest, CreateTokensWithZeroCountOrNoUndoListIsQuiet)
{
    rules::TokenAppearance look;
    look.name = "Test Soldier";
    look.pt = "1/1";
    look.types = "Creature Soldier";
    look.row = 0;
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    QList<ResolveUndoStep> steps;
    GameEventStorage ges;
    EXPECT_TRUE(effecthandlers::createTokens(ges, players[0], table, look, QString(), 0, &steps).isEmpty());
    EXPECT_TRUE(steps.isEmpty());
    EXPECT_EQ(effecthandlers::createTokens(ges, players[0], table, look, QString(), 2).size(), 2);
    EXPECT_TRUE(steps.isEmpty());
    const QList<Server_Card *> sized =
        effecthandlers::createTokens(ges, players[0], table, look, QString(), 1, &steps, "3/3");
    ASSERT_EQ(sized.size(), 1);
    EXPECT_EQ(sized[0]->getPT(), QString("3/3"));
    EXPECT_EQ(steps.size(), 1);
}

} // namespace
