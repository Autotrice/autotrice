/** @file unless_nonmana_test.cpp
 *  @brief Discard with UnlessType$ non-mana UnlessCost$ parts paid through effect links (Return, ExileFromGrave,
 * SubCounter, AddCounter). Made-up Forge scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The `RNG_Abstract *rng` global this test sets comes from the shared movecard test library.
namespace
{

using movecard_test::LowestRng;

using QuietUserInterface = movecard_test::RevealRecordingUserInterface;

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"ret", "Name:Test Ret\nManaCost:3 W\nTypes:Enchantment\n"
            "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Return<1/Creature/creature> | UnlessPayer$ "
            "TriggeredCardController\n"},
    // CR 118.3: exiling a permanent you control is a cost like returning one.
    {"expay", "Name:Test Expay\nManaCost:3 W\nTypes:Enchantment\n"
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Exile<1/Creature/creature> | UnlessPayer$ "
              "TriggeredCardController\n"},
    {"exi", "Name:Test Exi\nManaCost:3 W\nTypes:Enchantment\n"
            "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ ExileFromGrave<2/Card/cards> | UnlessPayer$ "
            "TriggeredCardController\n"},
    {"cog", "Name:Test Cog\nManaCost:3 W\nTypes:Artifact\n"
            "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ SubCounter<1/OIL> | UnlessPayer$ You\n"},
    {"add", "Name:Test Add\nManaCost:3 W\nTypes:Artifact\n"
            "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ AddCounter<1/OIL/CARDNAME> | UnlessPayer$ "
            "TriggeredCardController | UnlessSwitched$ True\n"},
    // L1a: UnlessPayer$ Opponent: each opponent of the controller is asked in turn order until one pays.
    {"opp", "Name:Test Opp\nManaCost:3 W\nTypes:Enchantment\n"
            "T:Mode$ Drawn | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Return<1/Creature/creature> | UnlessPayer$ "
            "Opponent\n"},
    // t5b-cost-unless: the activator (the controller of this link) draws when another player pays (Shakedown Heavy,
    // Development), so the payer's own hand and library are not used.
    {"dra", "Name:Test Dra\nManaCost:3 W\nTypes:Enchantment\n"
            "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Draw<1/Player.Activator> | UnlessPayer$ "
            "Opponent\n"},
    // L1a: Remembered names players an earlier discard saw; none were remembered, so it can't be resolved.
    {"rem", "Name:Test Rem\nManaCost:3 W\nTypes:Enchantment\n"
            "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Return<1/Creature/creature> | UnlessPayer$ "
            "Remembered\n"},
    // L1a: RepeatEach over cards: each card's own controller is the payer for the link that hits them.
    {"rec", "Name:Test Rec\nManaCost:3 W\nTypes:Enchantment\n"
            "T:Mode$ Drawn | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | Execute$ TrigEach\n"
            "SVar:TrigEach:DB$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBHit\n"
            "SVar:DBHit:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 3 | UnlessCost$ PayLife<1> | "
            "UnlessPayer$ RememberedController\n"},
    // L1b: PayEnergy<X> with the amount counted from an SVar, and Mandatory PayEnergy<N>, on an ordinary link.
    {"nvar", "Name:Test Nvar\nManaCost:3 W\nTypes:Enchantment\n"
             "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ PayEnergy<X> | UnlessPayer$ You | "
             "UnlessSwitched$ True\n"
             "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"nman", "Name:Test Nman\nManaCost:3 W\nTypes:Enchantment\n"
             "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Mandatory PayEnergy<2> | UnlessPayer$ You | "
             "UnlessSwitched$ True\n"},
    // L1c: UnlessPayer$ Player with a sacrifice: each player in turn, the payer sacrifices from their own cards, and
    // `;` alternatives name either kind.
    {"pany", "Name:Test Pany\nManaCost:3 W\nTypes:Enchantment\n"
             "T:Mode$ Drawn | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Sac<1/Creature;Land/creature or land> | "
             "UnlessPayer$ Player\n"},
    // L1d: UnlessCost$ DamageYou<N> asked of every player in turn: the source deals the damage to whoever pays.
    {"dany", "Name:Test Dany\nManaCost:3 W\nTypes:Enchantment\n"
             "T:Mode$ Drawn | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ DamageYou<4> | UnlessPayer$ Player\n"},
    // CR 118.3: "you" in a cost is the payer, so the payer's own creature matches Creature.YouCtrl.
    {"pown", "Name:Test Pown\nManaCost:3 W\nTypes:Enchantment\n"
             "T:Mode$ Drawn | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Sac<1/Creature.YouCtrl/creature you "
             "control> | UnlessPayer$ Player\n"},
    // #2338: a graveyard payment whose filter names "you": the payer's own creature cards, not the caster's.
    {"gown", "Name:Test Gown\nManaCost:3 W\nTypes:Enchantment\n"
             "T:Mode$ Drawn | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ ExileFromGrave<1/Creature.YouOwn/creature card "
             "you own> | UnlessPayer$ Player\n"},
    // t8-319: "exile this spell and two cards named Forest from your graveyard. If you do, ..." (Dragon's Approach).
    {"apr", "Name:Test Approach\nManaCost:2 R\nTypes:Sorcery\n"
            "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBBonus\n"
            "SVar:DBBonus:DB$ GainLife | LifeAmount$ 5 | UnlessCost$ ExileFromGrave<2/Card.namedForest> "
            "ExileFromStack<1/Card.Self> | UnlessSwitched$ True | UnlessPayer$ You\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Ret", "Test Expay", "Test Exi", "Test Cog", "Test Add", "Test Opp", "Test Dra", "Test Rem", "Test Rec",
          "Test Nvar", "Test Nman", "Test Pany", "Test Dany", "Test Pown", "Test Gown", "Test Approach"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UnlessNonManaTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    ResponseContainer rc{0};

    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .automate = automate}, rc);
        if (HasFatalFailure()) {
            return;
        }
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

    /// The pending question's responder picks the options at @p picks.
    Response::ResponseCode answer(const QList<int> &picks)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (int pick : picks) {
            response.add_option(pick);
        }
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Gives @p p an "Energy" counter holding @p amount.
    void giveEnergy(Server_Player *p, int amount)
    {
        Command_CreateCounter create;
        create.set_counter_name("Energy");
        create.mutable_counter_color()->set_r(1);
        create.mutable_counter_color()->set_g(1);
        create.mutable_counter_color()->set_b(1);
        create.set_radius(20);
        ResponseContainer rc2(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdCreateCounter(create, rc2, ges), Response::RespOk);
        ASSERT_TRUE(p->getCounters().value(energyId(p))->setCount(amount));
    }

    static int energyId(Server_Player *p)
    {
        for (const Server_Counter *counter : p->getCounters()) {
            if (counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
                return counter->getId();
            }
        }
        return -1;
    }

    static int energyOf(Server_Player *p)
    {
        const int id = energyId(p);
        return id < 0 ? 0 : p->getCounters().value(id)->getCount();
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
};

int lifeOf(Server_Player *player)
{
    return player->getCounters().value(0)->getCount();
}

int count(Server_Player *p, const char *zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *c : p->getZones().value(zoneName)->getCards()) {
        n += c->getName() == name ? 1 : 0;
    }
    return n;
}

int oil(const Server_Card *card)
{
    return card->getCounter(card->counterIdForType(QStringLiteral("OIL")));
}

using rules::UnlessSpec;

UnlessSpec parseUnless(const char *text)
{
    return UnlessSpec::parse(rules::ScriptAbility::parse(QString::fromLatin1(text)));
}

TEST(UnlessNonManaSupportTest, TheNewPartsAreReadForYouAndTheTriggeringPlayer)
{
    for (const char *link :
         {"DB$ Tap | UnlessCost$ SubCounter<2/OIL> | UnlessPayer$ You",
          "DB$ Tap | UnlessCost$ SubCounter<1/P1P1> | UnlessPayer$ You",
          "DB$ Tap | UnlessCost$ AddCounter<1/P1P1/CARDNAME> | UnlessPayer$ TriggeredPlayer",
          "DB$ Tap | UnlessCost$ Return<1/Permanent.nonLand/nonland permanent> | UnlessPayer$ You",
          "DB$ Tap | UnlessCost$ Return<1/Creature.Other/other creature> | UnlessPayer$ You",
          "DB$ Tap | UnlessCost$ Return<3/Land.Basic> | UnlessPayer$ TriggeredCardController",
          "DB$ Tap | UnlessCost$ Return<1/Land.nonLair/non-Lair land> | UnlessPayer$ You",
          "DB$ Tap | UnlessCost$ tapXType<1/Creature> | UnlessPayer$ You",
          "DB$ Tap | UnlessCost$ Reveal<1/Swamp;Mountain/Swamp or Mountain> | UnlessPayer$ You",
          "DB$ Tap | UnlessCost$ AddCounter<1/M1M1/Creature.YouCtrl/a creature you control> | UnlessPayer$ You",
          "DB$ Tap | UnlessCost$ AddCounter<1/Stun/Card.targetedBy/stun counter on targeted creature> | UnlessPayer$ "
          "You",
          "DB$ Tap | UnlessCost$ ExileFromGrave<3/Card> | UnlessPayer$ You",
          "DB$ Tap | UnlessCost$ ExileFromGrave<1/Creature;Enchantment/creature or enchantment card>"}) {
        const UnlessSpec spec = parseUnless(link);
        EXPECT_TRUE(spec.isSupported()) << link;
        EXPECT_TRUE(spec.hasPart) << link;
        EXPECT_TRUE(spec.paymentLink().isValid()) << link;
        EXPECT_FALSE(spec.partText().isEmpty()) << link;
    }
}

TEST(UnlessNonManaSupportTest, UnsupportedFormsKeepTheirCostReason)
{
    for (const char *cost :
         {"PayEnergy<X>", "Return<X/Land>", "SubCounter<1/LOYALTY>", "SubCounter<X/OIL>", "Return<0/Land>"}) {
        const UnlessSpec spec =
            parseUnless((std::string("DB$ Tap | UnlessCost$ ") + cost + " | UnlessPayer$ You").c_str());
        EXPECT_FALSE(spec.hasPart) << cost;
        EXPECT_EQ(spec.unsupported, QStringList{QStringLiteral("unless:cost:") + QString::fromLatin1(cost)}) << cost;
    }
}

TEST(UnlessNonManaSupportTest, TopGraveyardCreatureIsAPayableExile)
{
    // The selector is now read, so exiling the top creature card of the graveyard is a payable part.
    const UnlessSpec spec =
        parseUnless("DB$ Tap | UnlessCost$ ExileFromGrave<1/Card.TopGraveyardCreature> | UnlessPayer$ You");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.hasPart);
}

TEST(UnlessNonManaSupportTest, DefinedPayersAreReadForNonManaCosts)
{
    for (const char *payer :
         {"Opponent", "Player.Opponent", "Remembered", "ChosenPlayer", "EnchantedController", "EnchantedPlayer",
          "TriggeredTarget", "TriggeredDefendingPlayer", "TriggeredAttackerController", "TriggeredSourceController"}) {
        for (const char *cost : {"Return<1/Land>", "ExileFromGrave<1/Card>", "Discard<1/Card>", "PayLife<2>"}) {
            const UnlessSpec spec =
                parseUnless((std::string("DB$ Tap | UnlessCost$ ") + cost + " | UnlessPayer$ " + payer).c_str());
            EXPECT_TRUE(spec.isSupported()) << cost << " " << payer;
            EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined) << cost << " " << payer;
            EXPECT_EQ(spec.payerText, QString::fromLatin1(payer));
        }
        // A literal mana cost too.
        EXPECT_EQ(parseUnless((std::string("DB$ Tap | UnlessCost$ 2 | UnlessPayer$ ") + payer).c_str()).payer,
                  UnlessSpec::Payer::Defined)
            << payer;
    }
}

TEST(UnlessNonManaSupportTest, ARepeatEachCardsControllerIsAPayer)
{
    const QMap<QString, QString> svars{
        {"DBA", "DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 3 | UnlessCost$ PayLife<1> | "
                "UnlessPayer$ RememberedController"}};
    const auto plan = rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA"), svars);
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    // The support check reads no controller; each iteration names the card's own.
    for (const auto &[id, expected] : {std::pair<int, const char *>{-1, "RepeatEachPlayer"},
                                       std::pair<int, const char *>{2, "RepeatEachPlayer:2"}}) {
        const auto chain = plan.instantiateCard(id);
        ASSERT_EQ(chain.size(), 1);
        EXPECT_EQ(chain.first().param(QStringLiteral("UnlessPayer")), QString::fromLatin1(expected));
        const UnlessSpec spec = UnlessSpec::parse(chain.first());
        EXPECT_TRUE(spec.isSupported());
        EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined);
        EXPECT_TRUE(rules::checkAbilityLink(chain.first(), false, nullptr, rules::TriggerScope(), false).isEmpty());
    }
    // #2768: outside a RepeatEach it is the controller of a card the source remembers. The card's owner is not read.
    const UnlessSpec outside = parseUnless("DB$ Tap | UnlessCost$ PayLife<1> | UnlessPayer$ RememberedController");
    EXPECT_TRUE(outside.isSupported()) << outside.unsupported.join(",").toStdString();
    EXPECT_EQ(outside.payer, UnlessSpec::Payer::Defined);
    EXPECT_FALSE(parseUnless("DB$ Tap | UnlessCost$ PayLife<1> | UnlessPayer$ RememberedOwner").isSupported());
}

TEST(UnlessNonManaSupportTest, ADefinedPayerPaysThroughLinksNamingOnlyThatPlayer)
{
    const UnlessSpec spec = parseUnless("DB$ Tap | UnlessCost$ Return<1/Land> | UnlessPayer$ Opponent");
    ASSERT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("DefinedPlayer")), QStringLiteral("Opponent"));
    const QList<rules::ScriptAbility> links = spec.paymentLinks(2);
    ASSERT_EQ(links.size(), 1);
    EXPECT_EQ(links.first().param(QStringLiteral("DefinedPlayer")), QStringLiteral("RepeatEachPlayer:2"));
}

TEST(UnlessNonManaSupportTest, EveryPartKindCanBePaidByOneNamedPayer)
{
    rules::TriggerScope drawn;
    drawn.hasTriggeredPlayer = true;
    for (const char *cost : {"Return<1/Land>", "ExileFromGrave<1/Card>", "Discard<1/Card>", "Discard<1/Hand>",
                             "Sac<1/Creature>", "PayLife<2>", "DamageYou<2>", "Draw<1>"}) {
        const UnlessSpec spec =
            parseUnless((std::string("DB$ Tap | UnlessCost$ ") + cost + " | UnlessPayer$ Opponent").c_str());
        ASSERT_TRUE(spec.isSupported()) << cost;
        const QList<rules::ScriptAbility> links = spec.paymentLinks(3);
        ASSERT_FALSE(links.isEmpty()) << cost;
        for (const rules::ScriptAbility &link : links) {
            EXPECT_TRUE(rules::checkAbilityLink(link, false, nullptr, drawn, false).isEmpty())
                << cost << ": " << rules::checkAbilityLink(link, false, nullptr, drawn, false).join(',').toStdString();
        }
    }
}

TEST(UnlessNonManaSupportTest, PayerFormsThePlayerSpecDoesNotReadStayUnsupported)
{
    // S3a1: DefendingPlayer and ThisTargetedController are read now (see unless_payer_spec_test).
    for (const char *payer : {"Nobody"}) {
        const UnlessSpec spec =
            parseUnless((std::string("DB$ Tap | UnlessCost$ Return<1/Land> | UnlessPayer$ ") + payer).c_str());
        EXPECT_FALSE(spec.isSupported()) << payer;
        EXPECT_EQ(spec.unsupported, QStringList{QStringLiteral("unless:payer:") + QString::fromLatin1(payer)}) << payer;
    }
}

TEST(UnlessNonManaSupportTest, ADefinedPayerTheTriggerDoesNotRecordIsRefused)
{
    // A Drawn trigger knows the drawing player but not an attacker's controller, and ChosenPlayer needs a ChoosePlayer.
    rules::TriggerScope drawn;
    drawn.hasTriggeredPlayer = true;
    const auto reasons = [&](const char *payer, bool chosen) {
        return rules::checkAbilityLink(
            rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | LifeAmount$ 1 | UnlessCost$ 2 | UnlessPayer$ %1")
                                            .arg(QString::fromLatin1(payer))),
            chosen, nullptr, drawn, false);
    };
    EXPECT_TRUE(reasons("Opponent", false).isEmpty());
    EXPECT_FALSE(reasons("TriggeredAttackerController", false).isEmpty());
    EXPECT_FALSE(reasons("ChosenPlayer", false).isEmpty());
    EXPECT_TRUE(reasons("ChosenPlayer", true).isEmpty());
}

TEST(UnlessNonManaSupportTest, DamageYouIsReadForEveryPayerAndAmount)
{
    // L1d: DamageYou<N> (N a number or an SVar) for You, a targeted payer and every player in turn.
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl")}};
    for (const char *payer : {"You", "Targeted", "TargetedController", "Player", "Opponent"}) {
        for (const char *amount : {"2", "4", "6", "X"}) {
            const UnlessSpec spec = UnlessSpec::parse(
                rules::ScriptAbility::parse(QStringLiteral("DB$ Destroy | ValidTgts$ Land | UnlessCost$ DamageYou<%1> "
                                                           "| UnlessPayer$ %2")
                                                .arg(QString::fromLatin1(amount), QString::fromLatin1(payer))),
                &svars);
            EXPECT_TRUE(spec.isSupported())
                << payer << " " << amount << ": " << spec.unsupported.join(',').toStdString();
            EXPECT_EQ(spec.part.kind, QStringLiteral("DamageYou")) << payer << " " << amount;
        }
    }
    // An SVar the server cannot read, or a part mixed with another one, keeps its reason.
    EXPECT_FALSE(UnlessSpec::parse(rules::ScriptAbility::parse(
                                       QStringLiteral("DB$ Destroy | UnlessCost$ DamageYou<Z> | UnlessPayer$ Player")),
                                   &svars)
                     .isSupported());
    EXPECT_FALSE(parseUnless("DB$ Destroy | UnlessCost$ DamageYou<2> PayLife<1> | UnlessPayer$ Player").isSupported());
}

TEST(UnlessNonManaSupportTest, TargetedAndAnyPayersPayTheirOwnPicks)
{
    // L1c: a Return or graveyard exile is picked from the payer's own cards, whoever is asked, so these are paid;
    // the source's own counters are not a resource a targeted or any player pays.
    for (const char *payer : {"Targeted", "TargetedController", "Player"}) {
        for (const char *cost : {"Return<1/Land>", "ExileFromGrave<1/Card>"}) {
            const UnlessSpec spec =
                parseUnless((std::string("DB$ Tap | UnlessCost$ ") + cost + " | UnlessPayer$ " + payer).c_str());
            EXPECT_TRUE(spec.isSupported()) << cost << " " << payer;
        }
        const UnlessSpec counter =
            parseUnless((std::string("DB$ Tap | UnlessCost$ SubCounter<1/OIL> | UnlessPayer$ ") + payer).c_str());
        EXPECT_FALSE(counter.isSupported()) << payer;
        EXPECT_EQ(counter.unsupported, QStringList{QStringLiteral("unless:cost:SubCounter<1/OIL>")}) << payer;
    }
}

TEST_F(UnlessNonManaTest, PayingReturnsTheOpponentsOwnPickAndSkipsTheEffect)
{
    startGame();
    place(players[0], "Test Ret", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE); // the watcher's own creature is never offered
    place(players[2], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Forest", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    const int inHand = count(players[1], ZoneNames::HAND, "Test Bear");

    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the payer picks";
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2) << "only the payer's own creatures";
    ASSERT_EQ(answer({1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), inHand + 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);

    // One undo unit: the creature comes back and nothing else changed.
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), inHand);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, PayingExileExilesTheOpponentsOwnPickAndSkipsTheEffect)
{
    startGame();
    place(players[0], "Test Expay", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE); // the watcher's own creature is never offered
    place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2) << "only the payer's own creatures";
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(UnlessNonManaTest, DecliningExileLetsTheEffectHappenAndExilesNothing)
{
    startGame();
    place(players[0], "Test Expay", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({1}), Response::RespOk); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(UnlessNonManaTest, DrawPaidByAnotherPlayerDrawsForTheActivator)
{
    startGame();
    place(players[0], "Test Dra", ZoneNames::TABLE);
    const int casterHand = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "an opponent pays";
    const int payerHand = int(zone(players[1], ZoneNames::HAND)->getCards().size());
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), casterHand + 1)
        << "the activator draws, not the payer";
    EXPECT_EQ(int(zone(players[1], ZoneNames::HAND)->getCards().size()), payerHand)
        << "the payer does not draw for themselves";
}

TEST_F(UnlessNonManaTest, DecliningReturnLetsTheEffectHappenAndPaysNothing)
{
    startGame();
    place(players[0], "Test Ret", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({1}), Response::RespOk); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(UnlessNonManaTest, ReturnWithNothingToReturnAsksNothingAndTheEffectHappens)
{
    startGame();
    place(players[0], "Test Ret", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE); // only another player has a creature
    place(players[1], "Forest", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "can't pay: not asked";
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(UnlessNonManaTest, PayingExileFromGraveExilesTheOpponentsOwnCardsAndUndoRestoresThem)
{
    startGame();
    place(players[0], "Test Exi", ZoneNames::TABLE);
    place(players[0], "Forest", ZoneNames::GRAVE);
    place(players[2], "Forest", ZoneNames::GRAVE);
    place(players[1], "Forest", ZoneNames::GRAVE);
    place(players[1], "Test Bear", ZoneNames::GRAVE);
    place(players[1], "Forest", ZoneNames::GRAVE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 3) << "the payer's graveyard only";
    ASSERT_EQ(answer({0, 1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().size(), 1);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 3);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(UnlessNonManaTest, ExileFromGraveWithTooFewCardsCannotBePaid)
{
    startGame();
    place(players[0], "Test Exi", ZoneNames::TABLE);
    place(players[1], "Forest", ZoneNames::GRAVE); // two are owed
    place(players[2], "Forest", ZoneNames::GRAVE);
    place(players[2], "Forest", ZoneNames::GRAVE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(UnlessNonManaTest, DecliningExileFromGraveLetsTheEffectHappen)
{
    startGame();
    place(players[0], "Test Exi", ZoneNames::TABLE);
    place(players[1], "Forest", ZoneNames::GRAVE);
    place(players[1], "Forest", ZoneNames::GRAVE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({1}), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(UnlessNonManaTest, PayingSubCounterRemovesOneFromTheSourceAndSkipsTheEffect)
{
    startGame();
    Server_Card *cog = place(players[0], "Test Cog", ZoneNames::TABLE);
    ASSERT_TRUE(cog->setCounterByType(QStringLiteral("OIL"), 2, nullptr));
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(oil(cog), 1);
    EXPECT_EQ(lifeOf(players[0]), life);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(oil(cog), 2);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, DecliningSubCounterKeepsTheCounterAndTheEffectHappens)
{
    startGame();
    Server_Card *cog = place(players[0], "Test Cog", ZoneNames::TABLE);
    ASSERT_TRUE(cog->setCounterByType(QStringLiteral("OIL"), 1, nullptr));
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({1}), Response::RespOk);
    EXPECT_EQ(oil(cog), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

TEST_F(UnlessNonManaTest, SubCounterWithNoCounterIsNotAskedAndTheEffectHappens)
{
    startGame();
    Server_Card *cog = place(players[0], "Test Cog", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(oil(cog), 0);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

TEST_F(UnlessNonManaTest, PayingAddCounterPutsOneOnTheSourceAndTheSwitchedEffectHappens)
{
    startGame();
    Server_Card *add = place(players[0], "Test Add", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_EQ(oil(add), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 3) << "switched: paying lets the effect happen";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(oil(add), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, DecliningAddCounterPutsNothingAndTheSwitchedEffectDoesNotHappen)
{
    startGame();
    Server_Card *add = place(players[0], "Test Add", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({1}), Response::RespOk);
    EXPECT_EQ(oil(add), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

} // namespace

TEST_F(UnlessNonManaTest, AnyPlayerSacrificesFromTheirOwnCardsOfEitherKindAndUndoRestoresThem)
{
    startGame();
    place(players[0], "Test Pany", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE); // the watcher's own permanents are not offered to others
    place(players[1], "Forest", ZoneNames::TABLE);    // a land counts for `Creature;Land`
    place(players[1], "Test Pany", ZoneNames::HAND);  // a card in hand is not a permanent
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the active player first";
    ASSERT_EQ(answer({1}), Response::RespOk); // declines
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // pays
    while (game->getPendingResolve() && game->getPendingResolve()->responderId == players[1]->getPlayerId()) {
        ASSERT_EQ(answer({0}), Response::RespOk); // their pick (the Forest is their only permanent)
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Forest"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Forest"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1) << "the declining player keeps theirs";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Forest"), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

// CR 118.3: "you" in a cost is the player paying it, so a non-caster payer's own creature matches Creature.YouCtrl
// and they are asked (before the fix the prompt was skipped as if declined).
TEST_F(UnlessNonManaTest, AnyPlayerWithAYouCtrlCreatureIsAskedToPay)
{
    startGame();
    place(players[0], "Test Pown", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE); // the other payer's own creature
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the payer controls a creature, so they are asked";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer({1}), Response::RespOk); // declines
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

// #2338: an opponent who pays `Sac<1/Creature.YouCtrl>` sacrifices their own creature; "you" is the payer, not the
// caster, so the payment is not counted as made with nothing sacrificed.
TEST_F(UnlessNonManaTest, AnOpponentPayingAYouCtrlSacrificeSacrificesTheirOwnCreatureAndUndoRestoresIt)
{
    startGame();
    place(players[0], "Test Pown", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE); // the caster's own creature: never the opponent's payment
    place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the active player first";
    ASSERT_EQ(answer({1}), Response::RespOk); // the caster declines
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // the opponent pays: their one creature goes, nothing to pick
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0) << "the payer sacrificed their own creature";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1) << "the caster keeps theirs";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

// #2338: an opponent with two creatures picks between their own two; the caster's creature is never offered.
TEST_F(UnlessNonManaTest, AnOpponentPayingAYouCtrlSacrificePicksOnlyAmongTheirOwnCreatures)
{
    startGame();
    place(players[0], "Test Pown", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({1}), Response::RespOk); // the caster declines
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // pays
    ASSERT_NE(game->getPendingResolve(), nullptr) << "two of their own creatures: they pick one";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2) << "only the payer's own creatures";
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

// #2338: a player with no creature of their own can't pay, even while the caster controls one.
TEST_F(UnlessNonManaTest, APayerWithNoCreatureOfTheirOwnCannotPayAYouCtrlSacrifice)
{
    startGame();
    place(players[0], "Test Pown", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE); // the caster's creature is not the opponents' to pay with
    place(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    ASSERT_EQ(answer({1}), Response::RespOk); // the caster declines
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId()) << "the player with none is skipped";
    ASSERT_EQ(answer({1}), Response::RespOk); // declines
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 3) << "nobody paid: the effect happens";
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
}

// #2338: the caster paying their own `Sac<1/Creature.YouCtrl>` still sacrifices their own creature.
TEST_F(UnlessNonManaTest, TheCasterPayingAYouCtrlSacrificeSacrificesTheirOwnCreature)
{
    startGame();
    place(players[0], "Test Pown", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // the caster pays
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << "nobody else's creature goes";
}

// #2338: a graveyard payment by a non-caster exiles a card of their own graveyard that their filter's "you" names.
TEST_F(UnlessNonManaTest, AnOpponentPayingAYouOwnGraveyardCostExilesTheirOwnCard)
{
    startGame();
    place(players[0], "Test Gown", ZoneNames::TABLE);
    place(players[0], "Forest", ZoneNames::GRAVE); // the caster has no creature card there: they can't pay
    place(players[1], "Test Bear", ZoneNames::GRAVE);
    place(players[1], "Forest", ZoneNames::GRAVE);
    place(players[2], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the caster can't pay";
    ASSERT_EQ(answer({0}), Response::RespOk); // pays: their one creature card goes, nothing to pick
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Forest"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Bear"), 1) << "another player's card is not theirs to pay with";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

// #2338: a payment link names the payer as "you" (CR 118.3), and the checker accepts the marker.
TEST(UnlessNonManaSupportTest, SacrificeAndDiscardPaymentLinksJudgeYouAgainstThePayer)
{
    const rules::UnlessSpec spec = rules::UnlessSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Sac<1/Creature.YouCtrl> | UnlessPayer$ Player")));
    const QList<rules::ScriptAbility> links = spec.paymentLinks(2);
    ASSERT_EQ(links.size(), 1);
    EXPECT_EQ(links.first().api, QStringLiteral("Sacrifice"));
    EXPECT_EQ(links.first().param(QStringLiteral("PayerIsYou")), QStringLiteral("True"));
    EXPECT_TRUE(rules::checkAbilityLink(links.first(), false, nullptr, rules::TriggerScope(), false).isEmpty())
        << rules::checkAbilityLink(links.first(), false, nullptr, rules::TriggerScope(), false).join(',').toStdString();
    const rules::UnlessSpec discard = rules::UnlessSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Discard<1/Creature> | UnlessPayer$ Player")));
    const QList<rules::ScriptAbility> discardLinks = discard.paymentLinks(2);
    ASSERT_EQ(discardLinks.size(), 1);
    EXPECT_EQ(discardLinks.first().param(QStringLiteral("PayerIsYou")), QStringLiteral("True"));
    EXPECT_TRUE(rules::checkAbilityLink(discardLinks.first(), false, nullptr, rules::TriggerScope(), false).isEmpty());
    const rules::UnlessSpec reveal = rules::UnlessSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Reveal<1/Card.YouOwn> | UnlessPayer$ Player")));
    const QList<rules::ScriptAbility> revealLinks = reveal.paymentLinks(2);
    ASSERT_EQ(revealLinks.size(), 1);
    EXPECT_EQ(revealLinks.first().param(QStringLiteral("PayerIsYou")), QStringLiteral("True"));
    EXPECT_TRUE(rules::checkAbilityLink(revealLinks.first(), false, nullptr, rules::TriggerScope(), false).isEmpty());
    // Graveyard and return payments name the payer's own zone (DefinedPlayer$) and are a Mandatory$ pick, so a
    // multi-type `EACH` cost there is refused for every payer alike, caster or not, rather than misjudged.
    const rules::UnlessSpec grave = rules::UnlessSpec::parse(rules::ScriptAbility::parse(QStringLiteral(
        "DB$ GainLife | LifeAmount$ 3 | UnlessCost$ ExileFromGrave<1/Creature.YouOwn> | UnlessPayer$ Player")));
    const QList<rules::ScriptAbility> graveLinks = grave.paymentLinks(2);
    ASSERT_EQ(graveLinks.size(), 1);
    EXPECT_EQ(graveLinks.first().param(QStringLiteral("DefinedPlayer")), QStringLiteral("RepeatEachPlayer:2"));
    EXPECT_EQ(graveLinks.first().param(QStringLiteral("Mandatory")), QStringLiteral("True"));
}

TEST_F(UnlessNonManaTest, AnyPlayerWithNothingToSacrificeIsNotAskedAndTheEffectHappens)
{
    startGame();
    place(players[0], "Test Pany", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody has a creature or land: nobody is asked";
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

TEST_F(UnlessNonManaTest, AnyPlayerTakesTheDamageAndTheEffectDoesNotHappenAndUndoRestoresTheLife)
{
    startGame();
    place(players[0], "Test Dany", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    const int other = lifeOf(players[1]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the active player first";
    ASSERT_EQ(answer({1}), Response::RespOk); // declines
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // pays: takes 4 damage
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[1]), other - 4) << "the payer, not the caster, is dealt the damage";
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), other);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, NobodyTakingTheDamageLetsTheEffectHappen)
{
    startGame();
    place(players[0], "Test Dany", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    const int other = lifeOf(players[1]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    for (int i = 0; i < 3 && game->getPendingResolve(); ++i) {
        ASSERT_EQ(answer({1}), Response::RespOk); // everyone declines in turn
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    EXPECT_EQ(lifeOf(players[1]), other);
}

TEST_F(UnlessNonManaTest, OpponentPayersAreAskedInTurnOrderUntilOnePaysAndPicksOnlyTheirOwnCards)
{
    startGame();
    place(players[0], "Test Opp", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE); // the watcher's own creature is never offered
    place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);

    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "turn order: the next seat first";
    ASSERT_EQ(answer({1}), Response::RespOk); // the first opponent declines
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // the second pays
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId()) << "the payer picks";
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2) << "only the payer's own creatures";
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << "the declining opponent keeps their creature";
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(count(players[2], ZoneNames::HAND, "Test Bear"), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, OpponentPayersWhoCannotPayAreNotAskedAndTheEffectHappensWhenNobodyPays)
{
    startGame();
    place(players[0], "Test Opp", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE); // opponent 1 has no creature to return
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId()) << "the one who can't pay is skipped";
    ASSERT_EQ(answer({1}), Response::RespOk); // declines
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(UnlessNonManaTest, EachRepeatedCardsControllerPaysForTheirOwnCard)
{
    startGame(); // three players
    place(players[0], "Test Rec", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life0 = lifeOf(players[0]);
    const int life1 = lifeOf(players[1]);
    const int life2 = lifeOf(players[2]);

    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // the first bear's controller pays
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId()) << "each controller for their own";
    ASSERT_EQ(answer({1}), Response::RespOk); // the second declines
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life0) << "never asked, never hit";
    EXPECT_EQ(lifeOf(players[1]), life1 - 1) << "paid 1 life instead of losing 3";
    EXPECT_EQ(lifeOf(players[2]), life2 - 3) << "declined: lost 3";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), life1);
    EXPECT_EQ(lifeOf(players[2]), life2);
}

TEST_F(UnlessNonManaTest, ARememberedPayerNobodyRememberedIsRefusedNotSkipped)
{
    startGame();
    place(players[0], "Test Rem", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    resolveCmd(players[0], offers(players[0])[0]);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "refused: nothing changed, the effect did not run free";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

// ---- L1b: energy unless costs ---------------------------------------------------------------------------------

namespace
{
const QMap<QString, QString> kEnergySvars{{"X", "Count$Valid Creature.YouCtrl"},
                                          {"Y", "Count$ChosenNumber"},
                                          {"N", "Targeted$CardManaCost"},
                                          {"P", "Count$xPaid"}};

UnlessSpec parseEnergy(const char *text)
{
    return UnlessSpec::parse(rules::ScriptAbility::parse(QString::fromLatin1(text)), &kEnergySvars);
}
} // namespace

TEST(UnlessEnergySupportTest, AnSvarAmountOnAnOrdinaryLinkIsAPart)
{
    for (const char *amount : {"X", "Y", "N"}) {
        const UnlessSpec spec = parseEnergy(
            (std::string("DB$ Pump | UnlessCost$ PayEnergy<") + amount + "> | UnlessPayer$ You | UnlessSwitched$ True")
                .c_str());
        EXPECT_TRUE(spec.isSupported()) << amount << spec.unsupported.join(',').toStdString();
        EXPECT_TRUE(spec.hasPart) << amount;
        EXPECT_FALSE(spec.mandatory) << amount;
        EXPECT_TRUE(UnlessSpec::isVariableAmount(spec.part)) << amount;
        EXPECT_EQ(spec.part.kind, QStringLiteral("PayEnergy"));
        EXPECT_EQ(spec.part.amountText, QString::fromLatin1(amount));
    }
}

TEST(UnlessEnergySupportTest, MandatoryEnergyIsPaidWithoutAsking)
{
    for (const char *amount : {"X", "Y", "2"}) {
        const UnlessSpec spec = parseEnergy((std::string("DB$ Token | UnlessCost$ Mandatory PayEnergy<") + amount +
                                             "> | UnlessPayer$ You | UnlessSwitched$ True")
                                                .c_str());
        EXPECT_TRUE(spec.isSupported()) << amount << spec.unsupported.join(',').toStdString();
        EXPECT_TRUE(spec.hasPart) << amount;
        EXPECT_TRUE(spec.mandatory) << amount;
    }
}

TEST(UnlessEnergySupportTest, UnreadableEnergyAmountsKeepTheirReason)
{
    // No SVar to read, a paid X (only a trigger's own cost asks it), and energy mixed with mana or another part.
    const auto reasons = [](const char *cost) {
        return parseEnergy((std::string("DB$ Pump | UnlessCost$ ") + cost + " | UnlessPayer$ You").c_str()).unsupported;
    };
    EXPECT_EQ(reasons("PayEnergy<Z>"), QStringList{QStringLiteral("unless:cost:PayEnergy<Z>")});
    EXPECT_EQ(reasons("PayEnergy<P>"), QStringList{QStringLiteral("unless:cost:PayEnergy<P>")});
    EXPECT_EQ(reasons("Mandatory PayEnergy<P>"), QStringList{QStringLiteral("unless:cost:Mandatory PayEnergy<P>")});
    EXPECT_FALSE(reasons("PayEnergy<X> PayLife<2>").isEmpty());
    // t5b-cost-unless: one energy part plus mana is one whole cost, like any single part.
    EXPECT_TRUE(reasons("1 PayEnergy<X>").isEmpty());
    // #2419: Mandatory on a lone payable part is paid without a question, whatever its kind.
    EXPECT_TRUE(reasons("Mandatory PayLife<2>").isEmpty());
    // Mandatory is not read beside several parts on an ordinary link.
    EXPECT_FALSE(reasons("Mandatory PayLife<2> Discard<1/Card>").isEmpty());
}

TEST_F(UnlessNonManaTest, PayingCountedEnergyTakesItAndTheSwitchedEffectHappens)
{
    startGame();
    place(players[0], "Test Nvar", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE); // X = 2
    giveEnergy(players[0], 3);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(energyOf(players[0]), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 3) << "switched: paying lets the effect happen";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(energyOf(players[0]), 3) << "one undo unit";
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, DecliningCountedEnergyKeepsItAndTheSwitchedEffectDoesNotHappen)
{
    startGame();
    place(players[0], "Test Nvar", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    giveEnergy(players[0], 3);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_EQ(answer({1}), Response::RespOk);
    EXPECT_EQ(energyOf(players[0]), 3);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, CountedEnergyTheyCannotAffordIsNotAskedAndTheSwitchedEffectDoesNotHappen)
{
    startGame();
    place(players[0], "Test Nvar", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE); // X = 2
    giveEnergy(players[0], 1);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(energyOf(players[0]), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, MandatoryEnergyIsPaidWithoutAskingAndUndoes)
{
    startGame();
    place(players[0], "Test Nman", ZoneNames::TABLE);
    giveEnergy(players[0], 3);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a payable Mandatory cost isn't asked";
    EXPECT_EQ(energyOf(players[0]), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 3);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(energyOf(players[0]), 3);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, MandatoryEnergyThePayerLacksMeansTheSwitchedEffectDoesNotHappen)
{
    startGame();
    place(players[0], "Test Nman", ZoneNames::TABLE);
    giveEnergy(players[0], 1); // needs 2
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(energyOf(players[0]), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, ExilingTheSpellAndTwoNamedCardsPaysTheSwitchedCostAndUndoRestoresThem)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Approach", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    place(players[0], "Forest", ZoneNames::GRAVE);
    place(players[0], "Forest", ZoneNames::GRAVE);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0}), Response::RespOk); // pay
    if (game->getPendingResolve()) {
        ASSERT_EQ(answer({0, 1}), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 6) << "the switched effect happens once the cost is paid";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 3) << "two copies and the spell itself";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessNonManaTest, TheApproachCostIsNotAskedWithoutEnoughNamedCards)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Approach", ZoneNames::STACK);
    place(players[0], "Forest", ZoneNames::GRAVE); // two are owed
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 1) << "unpaid, the switched effect does not happen";
}
