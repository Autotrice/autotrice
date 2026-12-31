// UMBRA-ARMOR (CR 702.89a): an Aura with umbra armor replaces the destruction of the permanent it enchants:
// all damage is removed from it and the Aura is destroyed instead. It is not regeneration (nothing taps and a
// "can't be regenerated" destruction still saves), sacrifice and zero toughness are not destruction, and two
// replacements for one destruction are the controller's choice, so the server refuses instead of picking.
// #2836: a sweep that destroys the permanent and the Aura moves the Aura once, together with everything else.
// Made-up cards.

#include "game/effect_handler.h"
#include "game/effects/resolve_arms.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"umbra", "Name:Test Umbra\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\nK:Umbra armor\n"},
    {"umbra2", "Name:Test Umbra Two\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\nK:Umbra armor\n"},
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"doomnoregen",
     "Name:Test Doom Plain\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | NoRegen$ True\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"smallbolt",
     "Name:Test Small Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"hardumbra",
     "Name:Test Hard Umbra\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\nK:Umbra armor\nK:Indestructible\n"},
    {"hardbear", "Name:Test Hard Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\nK:Indestructible\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"disk",
     "Name:Test Disk\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Artifact,Creature,Enchantment\n"},
    {"judgment", "Name:Test Judgment\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"countdisk",
     "Name:Test Counting Disk\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Artifact,Creature,Enchantment "
     "| "
     "RememberDestroyed$ True | SubAbility$ DBLife\nSVar:DBLife:DB$ GainLife | LifeAmount$ X | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
    {"twosteps",
     "Name:Test Two Steps\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Enchantment | SubAbility$ DBAll\n"
     "SVar:DBAll:DB$ DestroyAll | ValidCards$ Creature\n"},
    {"golem", "Name:Test Golem\nManaCost:5\nTypes:Artifact Creature Golem\nPT:4/4\n"},
    {"artifactsfirst",
     "Name:Test Artifacts First\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Artifact | "
     "RememberDestroyed$ True | SubAbility$ DBAll\nSVar:DBAll:DB$ DestroyAll | ValidCards$ Creature | "
     "RememberDestroyed$ True | SubAbility$ DBLife\nSVar:DBLife:DB$ GainLife | LifeAmount$ X | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
    {"creaturesfirst",
     "Name:Test Creatures First\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature | SubAbility$ "
     "DBAll\nSVar:DBAll:DB$ DestroyAll | ValidCards$ Enchantment\n"},
    {"sweepdoom",
     "Name:Test Sweep Doom\nManaCost:4\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Artifact | SubAbility$ DBDoom\n"
     "SVar:DBDoom:DB$ Destroy | ValidTgts$ Creature\n"},
    {"ifsweeps",
     "Name:Test Conditional Sweeps\nManaCost:4\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBArtifacts\n"
     "SVar:DBArtifacts:DB$ DestroyAll | ValidCards$ Artifact | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1 | "
     "SubAbility$ DBCreatures\nSVar:DBCreatures:DB$ DestroyAll | ValidCards$ Creature | ConditionCheckSVar$ X | "
     "ConditionSVarCompare$ GE2\nSVar:X:Count$ValidHand Card.YouOwn\n"},
    {"ifdoom", "Name:Test Conditional Doom\nManaCost:4\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBDoom\n"
               "SVar:DBDoom:DB$ Destroy | ValidTgts$ Creature | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
               "SVar:X:Count$ValidHand Card.YouOwn\n"},
    {"ultimatum",
     "Name:Test Ultimatum\nManaCost:4\nTypes:Sorcery\nA:SP$ Destroy | TargetMin$ 3 | TargetMax$ 3 | ValidTgts$ "
     "Permanent\n"},
    {"creaturewatch",
     "Name:Test Creature Watcher\nTypes:Land\nT:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
     "ValidCard$ Creature | TriggerZones$ Battlefield | Execute$ TrigGain\nSVar:TrigGain:DB$ GainLife | Defined$ You | "
     "LifeAmount$ 1\n"},
    {"enchantmentwatch",
     "Name:Test Enchantment Watcher\nTypes:Land\nT:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
     "ValidCard$ Enchantment | TriggerZones$ Battlefield | Execute$ TrigGain\nSVar:TrigGain:DB$ GainLife | Defined$ "
     "You "
     "| LifeAmount$ 1\n"},
    {"exiler",
     "Name:Test Exiler\nTypes:Land\nR:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ "
     "Card | "
     "ReplaceWith$ Exile\nSVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ "
     "ReplacedCard\n"},
    {"edict", "Name:Test Edict\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Sacrifice | Defined$ You | SacValid$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const auto &script : kScripts) {
            // The deck names the card, not the script key: "Name:..." is its first line.
            const QString text = QString::fromUtf8(script[1]);
            const QString name = text.mid(5, text.indexOf(QLatin1Char('\n')) - 5);
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class UmbraArmorTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *card = cards[i];
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return card; // not the last of the zone: an undone spell can be back on the stack
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p auraName from @p player's library onto the battlefield and attaches it to @p host.
    Server_Card *attach(Server_Player *player, const QString &auraName, Server_Card *host)
    {
        Server_Card *aura = put(player, auraName, ZoneNames::TABLE);
        EXPECT_NE(aura, nullptr);
        if (aura && host) {
            aura->setParentCard(host);
        }
        return aura;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Puts @p name on @p caster's stack, points it at @p target and resolves it.
    Response::ResponseCode
    castAt(Server_Player *caster, const QString &name, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (!spell) {
            return Response::RespInvalidData;
        }
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }
};

TEST_F(UmbraArmorTest, LethalDamageDestroysTheAuraInsteadAndOneUndoRestoresBoth)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);

    // Two damage first, so the undo of the save has something to bring back.
    GameEventStorage ges0;
    ASSERT_EQ(castAt(players[0], "Test Small Bolt", bear, ges0), Response::RespOk) << refusalOf(ges0).toStdString();
    ASSERT_EQ(bear->getDamage(), 2);

    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Bolt", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(bear->getDamage(), 0) << "umbra armor removes all damage";
    EXPECT_FALSE(bear->getTapped()) << "it is not regeneration";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra"), 1);
    EXPECT_EQ(bear->getAttachedCards().size(), 1);
}

TEST_F(UmbraArmorTest, ADestroyEffectDestroysTheAuraInstead)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Doom", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
}

TEST_F(UmbraArmorTest, NoRegenDestructionStillLetsTheAuraSave)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);
    // A shield it may not use: "can't be regenerated" is not "can't be saved".
    GameEventStorage shieldGes;
    ASSERT_EQ(castAt(players[0], "Test Shield", bear, shieldGes), Response::RespOk)
        << refusalOf(shieldGes).toStdString();
    ASSERT_EQ(game->buffs().regenShieldsOf(1, bear->getId()), 1);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Doom Plain", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
    EXPECT_EQ(game->buffs().regenShieldsOf(1, bear->getId()), 1) << "the shield was not spent";
}

TEST_F(UmbraArmorTest, TwoUmbrasAreTheControllersChoiceSoTheResolveIsRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra Two", bear), nullptr);
    GameEventStorage ges;
    EXPECT_NE(castAt(players[0], "Test Bolt", bear, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(bear->getDamage(), 0) << "a refusal changes nothing";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra Two"), 1);
}

TEST_F(UmbraArmorTest, AnUmbraAndARegenerationShieldAreTheControllersChoiceSoTheResolveIsRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", bear), nullptr);
    GameEventStorage shieldGes;
    ASSERT_EQ(castAt(players[0], "Test Shield", bear, shieldGes), Response::RespOk)
        << refusalOf(shieldGes).toStdString();
    ASSERT_EQ(game->buffs().regenShieldsOf(1, bear->getId()), 1);
    GameEventStorage ges;
    EXPECT_NE(castAt(players[0], "Test Bolt", bear, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(bear->getDamage(), 0) << "a refusal changes nothing";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra"), 1);
    EXPECT_EQ(game->buffs().regenShieldsOf(1, bear->getId()), 1);
}

TEST_F(UmbraArmorTest, OnlyTheEnchantedPermanentIsSaved)
{
    startGame();
    Server_Card *host = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(other, nullptr);
    ASSERT_NE(attach(players[1], "Test Umbra", host), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Bolt", other, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra"), 1);
}

TEST_F(UmbraArmorTest, ASacrificeIsNotDestructionSoTheAuraDoesNotSave)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(attach(players[0], "Test Umbra", bear), nullptr);
    Server_Card *edict = put(players[0], "Test Edict", ZoneNames::STACK);
    ASSERT_NE(edict, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], edict, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

// --- #2836: sweeps ---

class UmbraSweepTest : public UmbraArmorTest
{
protected:
    Server_Card *bear = nullptr; ///< player 1's creature with the Umbra
    Server_Card *umbra = nullptr;

    /// Player 1: a damaged Bear with @p auraName (controlled by @p auraController), another Bear, a Rock.
    /// Player 0: a Bear and a Rock.
    void board(const QString &auraName = "Test Umbra", int auraController = 1, const QString &host = "Test Bear")
    {
        startGame();
        bear = put(players[1], host, ZoneNames::TABLE);
        ASSERT_NE(bear, nullptr);
        umbra = attach(players[auraController], auraName, bear);
        ASSERT_NE(umbra, nullptr);
        ASSERT_NE(put(players[1], "Test Bear", ZoneNames::TABLE), nullptr);
        ASSERT_NE(put(players[1], "Test Rock", ZoneNames::TABLE), nullptr);
        ASSERT_NE(put(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
        ASSERT_NE(put(players[0], "Test Rock", ZoneNames::TABLE), nullptr);
        GameEventStorage ges;
        ASSERT_EQ(castAt(players[0], "Test Small Bolt", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_EQ(bear->getDamage(), 2);
    }

    Response::ResponseCode sweep(const QString &name, GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        return spell ? resolve(players[0], spell, ges) : Response::RespInvalidData;
    }

    static QStringList partials(const GameEventStorage &ges)
    {
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                reasons.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
        return reasons;
    }

    /// Every battlefield and graveyard by name, with each permanent's damage and host.
    QStringList snapshot() const
    {
        QStringList lines;
        for (Server_Player *p : players) {
            for (const char *zone : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE}) {
                for (const Server_Card *card : p->getZones().value(zone)->getCards()) {
                    lines.append(QStringLiteral("%1 %2 %3 damage %4 on %5")
                                     .arg(p->getPlayerId())
                                     .arg(QString::fromLatin1(zone), card->getName())
                                     .arg(card->getDamage())
                                     .arg(card->getParentCard() ? card->getParentCard()->getName() : QString()));
                }
            }
        }
        lines.sort();
        return lines;
    }

    void expectOnlyTheBearIsLeft()
    {
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
        EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
        EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Rock"), 1);
        EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
        EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Rock"), 1);
        EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
        EXPECT_EQ(bear->getDamage(), 0) << "umbra armor removes all damage";
        EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    }
};

TEST_F(UmbraSweepTest, ASweepOfTheAuraTooDestroysEverythingElseAndUndoRestoresIt)
{
    ASSERT_NO_FATAL_FAILURE(board());
    const QStringList before = snapshot();
    GameEventStorage ges;
    ASSERT_EQ(sweep("Test Disk", ges), Response::RespOk) << refusalOf(ges).toStdString();
    expectOnlyTheBearIsLeft();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
    EXPECT_TRUE(partials(ges).isEmpty()) << partials(ges).join("; ").toStdString();

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, TheOrderOnTheBattlefieldDoesNotMatter)
{
    startGame();
    umbra = put(players[1], "Test Umbra", ZoneNames::TABLE);
    ASSERT_NE(umbra, nullptr);
    ASSERT_NE(put(players[1], "Test Rock", ZoneNames::TABLE), nullptr);
    bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    umbra->setParentCard(bear);
    const QStringList before = snapshot();
    GameEventStorage ges;
    ASSERT_EQ(sweep("Test Disk", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Rock"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, ACreatureSweepDestroysTheAuraInstead)
{
    ASSERT_NO_FATAL_FAILURE(board());
    const QStringList before = snapshot();
    GameEventStorage ges;
    ASSERT_EQ(sweep("Test Judgment", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Rock"), 1);
    EXPECT_EQ(bear->getDamage(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, AnUmbraOfAnotherPlayerGoesToItsOwnGraveyard)
{
    ASSERT_NO_FATAL_FAILURE(board("Test Umbra", 0));
    const QStringList before = snapshot();
    for (const char *name : {"Test Disk", "Test Judgment"}) {
        GameEventStorage ges;
        ASSERT_EQ(sweep(name, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << name;
        EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1) << name;
        EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1) << name;
        EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Umbra"), 1) << name;
        EXPECT_EQ(bear->getDamage(), 0) << name;
        EXPECT_TRUE(partials(ges).isEmpty()) << name;
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk) << name;
        EXPECT_EQ(snapshot(), before) << name;
    }
}

TEST_F(UmbraSweepTest, AnIndestructibleUmbraStaysAndStillSaves)
{
    ASSERT_NO_FATAL_FAILURE(board("Test Hard Umbra"));
    const QStringList before = snapshot();
    for (const char *name : {"Test Disk", "Test Judgment"}) {
        GameEventStorage ges;
        ASSERT_EQ(sweep(name, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << name;
        EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1) << name;
        EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Hard Umbra"), 1) << name;
        EXPECT_EQ(umbra->getParentCard(), bear) << name;
        EXPECT_EQ(bear->getDamage(), 0) << name;
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk) << name;
        EXPECT_EQ(snapshot(), before) << name;
    }
    // Lethal damage reads it the same way.
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Bolt", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Hard Umbra"), 1);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(UmbraSweepTest, AnIndestructibleCreatureNeedsNoSaveSoTheUmbraJustDies)
{
    ASSERT_NO_FATAL_FAILURE(board("Test Umbra", 1, "Test Hard Bear"));
    const QStringList before = snapshot();
    GameEventStorage ges;
    ASSERT_EQ(sweep("Test Disk", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Hard Bear"), 1);
    EXPECT_EQ(bear->getDamage(), 2) << "nothing was replaced, so the damage stays";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Rock"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, TwoUmbrasStillRefuseTheWholeSweep)
{
    ASSERT_NO_FATAL_FAILURE(board());
    ASSERT_NE(attach(players[1], "Test Umbra Two", bear), nullptr);
    const QStringList before = snapshot();
    for (const char *name : {"Test Disk", "Test Judgment"}) {
        GameEventStorage ges;
        EXPECT_NE(sweep(name, ges), Response::RespOk) << name;
        EXPECT_FALSE(refusalOf(ges).isEmpty()) << name;
        EXPECT_EQ(snapshot(), before) << name;
    }
}

TEST_F(UmbraSweepTest, ARedirectedUmbraGoesWhereTheReplacementSendsIt)
{
    ASSERT_NO_FATAL_FAILURE(board());
    ASSERT_NE(put(players[2], "Test Exiler", ZoneNames::TABLE), nullptr);
    const QStringList before = snapshot();
    GameEventStorage ges;
    ASSERT_EQ(sweep("Test Disk", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Umbra"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Rock"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Rock"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, ACountOfWhatWasDestroyedHasTheAuraOnceAndNotTheSavedCreature)
{
    ASSERT_NO_FATAL_FAILURE(board());
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(sweep("Test Counting Disk", ges), Response::RespOk) << refusalOf(ges).toStdString();
    expectOnlyTheBearIsLeft();
    EXPECT_EQ(players[0]->getLifeTotal(), life + 5) << "two Bears, two Rocks and the Umbra";
}

TEST_F(UmbraSweepTest, TargetingTheCreatureAndItsUmbraStillDestroysTheThirdTarget)
{
    ASSERT_NO_FATAL_FAILURE(board());
    Server_Card *rock = nullptr;
    for (Server_Card *card : players[1]->getZones().value(ZoneNames::TABLE)->getCards()) {
        rock = card->getName() == "Test Rock" ? card : rock;
    }
    ASSERT_NE(rock, nullptr);
    const QStringList before = snapshot();
    Server_Card *spell = put(players[0], "Test Ultimatum", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    for (Server_Card *target : {bear, umbra, rock}) {
        ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Rock"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, DiesTriggersSeeEachCardThatLeftOnce)
{
    ASSERT_NO_FATAL_FAILURE(board());
    ASSERT_NE(put(players[2], "Test Creature Watcher", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[2], "Test Enchantment Watcher", ZoneNames::TABLE), nullptr);
    Server_Card *spell = put(players[0], "Test Disk", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ges.sendToGame(game);
    expectOnlyTheBearIsLeft();
    QMap<QString, int> offered;
    for (const Server_Card *card : players[2]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offered[card->getName()] += card->getOfferCount();
        }
    }
    int creatures = 0;
    int enchantments = 0;
    for (auto it = offered.cbegin(); it != offered.cend(); ++it) {
        creatures += it.key().contains("Creature Watcher") ? it.value() : 0;
        enchantments += it.key().contains("Enchantment Watcher") ? it.value() : 0;
    }
    EXPECT_EQ(creatures, 2) << "one Bear of each player, not the saved one";
    EXPECT_EQ(enchantments, 1) << "the Umbra";
}

TEST_F(UmbraSweepTest, AnUmbraDestroyedByAnEarlierStepIsRefused)
{
    ASSERT_NO_FATAL_FAILURE(board());
    const QStringList before = snapshot();
    GameEventStorage ges;
    EXPECT_NE(sweep("Test Two Steps", ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(snapshot(), before);
}

// --- #4859: a later destroy skips what an earlier link of the same resolve already removes (CR 608.2c) ---

TEST_F(UmbraSweepTest, ASecondSweepSkipsWhatTheFirstDestroysAndCountsItOnce)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Golem", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[1], "Test Rock", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[2], "Test Creature Watcher", ZoneNames::TABLE), nullptr);
    const QStringList before = snapshot();
    const int life = players[0]->getLifeTotal();
    Server_Card *spell = put(players[0], "Test Artifacts First", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ges.sendToGame(game);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Rock"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_TRUE(partials(ges).isEmpty()) << partials(ges).join("; ").toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), life + 3) << "the Golem, the Rock and the Bear, each once";
    int deaths = 0;
    for (const Server_Card *card : players[2]->getZones().value(ZoneNames::STACK)->getCards()) {
        deaths += card->isOfferedTrigger() ? card->getOfferCount() : 0;
    }
    EXPECT_EQ(deaths, 2) << "one leave event for the Golem, one for the Bear";

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(UmbraSweepTest, ASecondSweepSkipsTheUmbraThatSavedItsCreatureInTheFirst)
{
    ASSERT_NO_FATAL_FAILURE(board());
    const QStringList before = snapshot();
    GameEventStorage ges;
    ASSERT_EQ(sweep("Test Creatures First", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_TRUE(partials(ges).isEmpty()) << partials(ges).join("; ").toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, APermanentTheFirstSweepOnlyWouldHaveDestroyedIsNotSkipped)
{
    // The Golem is saved by its Umbra, so it is still there for the second sweep: refused, never silently kept.
    ASSERT_NO_FATAL_FAILURE(board("Test Umbra", 1, "Test Golem"));
    const QStringList before = snapshot();
    GameEventStorage ges;
    EXPECT_NE(sweep("Test Artifacts First", ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains("saved twice")) << refusalOf(ges).toStdString();
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, ATargetedDestroySkipsATargetTheSweepBeforeItDestroys)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    ASSERT_NE(golem, nullptr);
    ASSERT_NE(put(players[1], "Test Rock", ZoneNames::TABLE), nullptr);
    const QStringList before = snapshot();
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Sweep Doom", golem, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Rock"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, ASweepAfterAConditionalOneRefusesInsteadOfSkipping)
{
    // Whether the first sweep runs is only known when it is reached, so the second can't count on it.
    startGame();
    ASSERT_NE(put(players[1], "Test Golem", ZoneNames::TABLE), nullptr);
    const QStringList before = snapshot();
    GameEventStorage ges;
    EXPECT_NE(sweep("Test Conditional Sweeps", ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains("battlefield twice")) << refusalOf(ges).toStdString();
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, AStolenUmbraRefusesTheSweepInsteadOfBeingLeftBehind)
{
    ASSERT_NO_FATAL_FAILURE(board());
    umbra->setAnnotation("Owner: C");
    const QStringList before = snapshot();
    GameEventStorage ges;
    EXPECT_NE(sweep("Test Judgment", ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(snapshot(), before);
}

TEST_F(UmbraSweepTest, AConditionalDestroyOnlyRefusesWhenTheUmbraIsSentElsewhere)
{
    ASSERT_NO_FATAL_FAILURE(board());
    const QStringList before = snapshot();
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Conditional Doom", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Umbra"), 1);
    EXPECT_EQ(bear->getDamage(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(snapshot(), before);

    ASSERT_NE(put(players[2], "Test Exiler", ZoneNames::TABLE), nullptr);
    GameEventStorage again;
    EXPECT_NE(castAt(players[0], "Test Conditional Doom", bear, again), Response::RespOk);
    EXPECT_TRUE(refusalOf(again).contains("condition")) << refusalOf(again).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Umbra"), 1);
    EXPECT_EQ(bear->getDamage(), 2);
}

TEST_F(UmbraSweepTest, ACardThatAlreadyLeftDoesNotKeepTheOthersAndIsReported)
{
    ASSERT_NO_FATAL_FAILURE(board());
    resolvearms::Step step{resolvearms::Step::LeaveBattlefield, {}, 0};
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[1]->getZones().value(ZoneNames::GRAVE);
    step.cards[{players[1], players[1]}] = table->getCards();
    const int planned = int(table->getCards().size());
    CardToMove move;
    move.set_card_id(umbra->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, table, {&move}, grave, 0, 0), Response::RespOk);

    QList<ResolveUndoStep> undoSteps;
    QList<Event_GameLogNotice> notices;
    resolvearms::runLeaveStep(
        game, server.library, step, "Test Disk", [](Server_Card *) { return 0; }, ges, undoSteps, notices);
    EXPECT_TRUE(table->getCards().isEmpty());
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().notice_type(), Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(undoSteps.size(), 1);
    EXPECT_EQ(undoSteps.first().leftBattlefield.size(), planned - 1) << "undo only brings back what this step moved";
}

} // namespace

// CR 122.1c: a shield counter replaces destruction and prevents damage; each use takes one counter off.
namespace
{
int shields(Server_Card *card)
{
    return card->getCounter(card->counterIdForType(QStringLiteral("shield")));
}
} // namespace

TEST_F(UmbraArmorTest, AShieldCounterReplacesDestructionAndComesOff)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("shield"), 1));
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Doom", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(shields(bear), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(shields(bear), 1);
}

TEST_F(UmbraArmorTest, AShieldCounterPreventsDamageAndComesOff)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("shield"), 1));
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Small Bolt", bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(shields(bear), 0);
    GameEventStorage ges2;
    ASSERT_EQ(castAt(players[0], "Test Small Bolt", bear, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(bear->getDamage(), 2) << "the counter is gone, so the next damage lands";
}

TEST_F(UmbraArmorTest, AShieldCounterSavesFromADestroyAllToo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("shield"), 1));
    Server_Card *other = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(other, nullptr);
    Server_Card *spell = put(players[0], "Test Judgment", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(shields(bear), 0);
}
