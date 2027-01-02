#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_kick_from_game.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using QuietUserInterface = movecard_test::SentEventsUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"twofold",
     "Name:Test Twofold\nManaCost:B\nTypes:Instant\nA:SP$ Charm | Choices$ DBMake,DBPick | CharmNum$ 2\n"
     "SVar:DBMake:DB$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | TokenOwner$ You | SpellDescription$ "
     "Make a snake.\nSVar:DBPick:DB$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ 1 | SpellDescription$ "
     "Sacrifice a creature.\n"},
    {"manifold",
     "Name:Test Manifold\nManaCost:B\nTypes:Instant\nA:SP$ Charm | Choices$ DBMake,DBGain | CharmNum$ X | "
     "CanRepeatModes$ True | SubAbility$ DBPick\nSVar:X:Number$2\n"
     "SVar:DBMake:DB$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | TokenOwner$ You | SpellDescription$ "
     "Make a snake.\nSVar:DBGain:DB$ GainLife | LifeAmount$ 1 | SpellDescription$ Gain 1 life.\n"
     "SVar:DBPick:DB$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ 1\n"},
    {"recoil",
     "Name:Test Recoil\nManaCost:U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | "
     "Destination$ Hand | SubAbility$ DBPick\nSVar:DBPick:DB$ Discard | Defined$ TargetedOwner | NumCards$ 1 | Mode$ "
     "TgtChoose\n"},
    {"levy",
     "Name:Test Levy\nManaCost:B\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You | SubAbility$ DBPick\nSVar:DBPick:DB$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ "
     "1\n"},
    {"study",
     "Name:Test Study\nManaCost:U\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Artifact | Origin$ Battlefield | "
     "Destination$ Hand | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBPick\nSVar:DBPick:DB$ Discard | Defined$ "
     "TargetedOwner | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"barrow",
     "Name:Test Barrow\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Creature | Destination$ Graveyard | ReplaceWith$ Exiled\n"
     "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"kiln",
     "Name:Test Kiln\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Artifact | Destination$ Graveyard | ReplaceWith$ Exiled\n"
     "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"witness",
     "Name:Test Witness\nManaCost:1 W\nTypes:Enchantment\nT:Mode$ ChangesZone | Origin$ Any | Destination$ "
     "Battlefield | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigGain | "
     "TriggerDescription$ Whenever a creature enters, gain 1 life.\nSVar:TrigGain:DB$ GainLife | Defined$ You | "
     "LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"snake", "Name:Test Snake\nManaCost:1 G\nTypes:Creature Snake\nPT:1/1\nK:Deathtouch\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 R\nTypes:Creature Ogre\nPT:5/5\n"},
    {"mindaura", "Name:Test Mind Aura\nManaCost:3 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ You\n"},
    {"command", "Name:Test Command\nManaCost:1 R\nTypes:Instant\n"
                "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 2 | SubAbility$ DBDiscard\n"
                "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 2 | Mode$ TgtChoose\n"},
    {"crawler", "Name:Test Crawler\nManaCost:3\nTypes:Artifact Creature Construct\nPT:*/*\n"
                "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
                "SVar:X:Count$ValidHand Card\n"},
    {"piercing", "Name:Test Piercing\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBDmg\n"
                 "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 1 | "
                 "DamageSource$ ParentTarget | SubAbility$ DBPick\n"
                 "SVar:DBPick:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"husk", "Name:Test Husk\nManaCost:1\nTypes:Creature Husk\nPT:0/0\n"},
    {"herald",
     "Name:Test Herald\nManaCost:1 W\nTypes:Enchantment\nT:Mode$ ChangesZone | Origin$ Any | Destination$ "
     "Battlefield | ValidCard$ Creature | TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ "
     "Whenever a creature enters, gain 1 life.\nSVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"raise",
     "Name:Test Raise\nManaCost:1 W\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Enchantment.YouCtrl | Origin$ "
     "Graveyard | Destination$ Battlefield | SubAbility$ DBPick\nSVar:DBPick:DB$ Sacrifice | Defined$ You | "
     "SacValid$ Permanent | Amount$ 1\n"},
    {"chronicle",
     "Name:Test Chronicle\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ w_saga_test | "
     "TokenOwner$ You | SubAbility$ DBPick\nSVar:DBPick:DB$ Sacrifice | Defined$ You | SacValid$ Permanent | "
     "Amount$ 1\n"},
    {"saga", "Name:Test Saga\nManaCost:2 W\nTypes:Enchantment Saga\nK:Chapter:3:DBOne,DBTwo,DBThree\n"
             "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\nSVar:DBTwo:DB$ GainLife | LifeAmount$ 2\n"
             "SVar:DBThree:DB$ GainLife | LifeAmount$ 3\n"},
    {"ahead", "Name:Test Ahead\nManaCost:W\nTypes:Enchantment Saga\nK:Read ahead\nK:Chapter:2:DBOne,DBTwo\n"
              "SVar:DBOne:DB$ GainLife | LifeAmount$ 1\nSVar:DBTwo:DB$ GainLife | LifeAmount$ 1\n"},
    {"leaf", "Name:Test Leaf\nManaCost:1\nTypes:Artifact\n"},
    // Clears what it remembers, asks what to sacrifice, then remembers what it destroys; a second ability reads
    // it.
    {"archive", "Name:Test Archive\nManaCost:1\nTypes:Artifact\n"
                "A:AB$ Token | Cost$ 0 | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | TokenOwner$ You | "
                "SubAbility$ DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBPick\n"
                "SVar:DBPick:DB$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ 1 | SubAbility$ DBWreck\n"
                "SVar:DBWreck:DB$ DestroyAll | ValidCards$ Enchantment | RememberDestroyed$ True\n"
                "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    {"drown", "Name:Test Drown\nManaCost:1 B B\nTypes:Sorcery\n"
              "A:SP$ PumpAll | ValidCards$ Creature | NumAtt$ -2 | NumDef$ -2 | SubAbility$ DBScry\n"
              "SVar:DBScry:DB$ Scry | ScryNum$ 1\n"},
    {"scorch", "Name:Test Scorch\nManaCost:2 R\nTypes:Sorcery\n"
               "A:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 2 | SubAbility$ DBScry\n"
               "SVar:DBScry:DB$ Scry | ScryNum$ 1\n"},
    {"pop_scorch", "Name:Test Pop Scorch\nManaCost:2 R\nTypes:Sorcery\n"
                   "A:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 2 | SubAbility$ DBPop\n"
                   "SVar:DBPop:DB$ ChangeZoneAll | ChangeType$ Creature.Bear | Origin$ Battlefield | Destination$ "
                   "Graveyard | SubAbility$ DBScry\n"
                   "SVar:DBScry:DB$ Scry | ScryNum$ 1\n"},
    {"land", "Name:Test Land\nTypes:Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Archive",  "Test Recoil",  "Test Levy",     "Test Study",     "Test Barrow",    "Test Kiln",
          "Test Witness",  "Test Rock",    "Test Leaf",     "Test Bear",      "Test Snake",     "Test Ogre",
          "Test Piercing", "Test Husk",    "Test Herald",   "Test Raise",     "Test Chronicle", "Test Saga",
          "Test Ahead",    "Test Twofold", "Test Manifold", "Test Mind Aura", "Test Command",   "Test Crawler",
          "Test Drown",    "Test Land",    "Test Scorch",   "Test Pop Scorch"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

int snakesOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getTokenScript() == QLatin1String("g_1_1_snake_test") ? 1 : 0;
    }
    return n;
}

int notices(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        n += event.HasExtension(Event_GameLogNotice::ext) &&
                     event.GetExtension(Event_GameLogNotice::ext).notice_type() == type
                 ? 1
                 : 0;
    }
    return n;
}

int partialNotices(const GameEventStorage &ges)
{
    return notices(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
}

/// The prompt requests @p ui was sent.
QList<ServerInfo_Prompt> promptsSentTo(const QuietUserInterface *ui)
{
    QList<ServerInfo_Prompt> prompts;
    for (const GameEvent &event : ui->sent) {
        if (event.HasExtension(Event_PromptRequest::ext)) {
            prompts.append(event.GetExtension(Event_PromptRequest::ext).prompt());
        }
    }
    return prompts;
}

class ResolvePauseTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n");
        server.library.addTokenScript(
            "g_1_1_snake_test", "Name:Snake Token\nManaCost:no cost\nTypes:Creature Snake\nPT:1/1\nColors:green\n");
        server.library.addTokenScript("w_saga_test",
                                      "Name:Saga Token\nManaCost:no cost\nTypes:Enchantment Saga\nColors:white\n"
                                      "K:Chapter:2:DBOne,DBTwo\nSVar:DBOne:DB$ GainLife | LifeAmount$ 1\n"
                                      "SVar:DBTwo:DB$ GainLife | LifeAmount$ 1\n");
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
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Every command goes through processGameCommand, as a client's does: that is where triggers are held or offered.
    static Response::ResponseCode run(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return run(player, command, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        return run(player, command, ges);
    }

    /// Answers the open question with the option for card @p cardId.
    Response::ResponseCode answer(Server_Player *player, int cardId, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == cardId) {
                cmd->add_option(i);
                return run(player, command, ges);
            }
        }
        ADD_FAILURE() << "card " << cardId << " is not an option";
        return Response::RespContextError;
    }

    /// Answers the open question with several option indices.
    Response::ResponseCode answerMany(Server_Player *player, const QList<int> &options, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        for (int option : options) {
            cmd->add_option(option);
        }
        return run(player, command, ges);
    }

    /// Moves a card between two of @p player's own zones by hand.
    static Response::ResponseCode moveByHand(Server_Player *player, const char *from, const char *to, int cardId)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(cardId);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        return run(player, command, ges);
    }

    static QStringList names(Server_Player *player, const char *zone)
    {
        QStringList out;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            out.append(card->getName());
        }
        out.sort();
        return out;
    }

    static Server_Card *named(Server_Player *player, const char *zone, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(zone)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode attachCard(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdAttachCard(cmd, rc, ges);
    }

    /// Player 1 controls a Leaf and holds a Rock; player 0 casts Test Recoil at the Leaf, which stops at the discard.
    Server_Card *recoilTheLeaf(GameEventStorage &ges)
    {
        Server_Card *leaf = put(players[1], "Test Leaf", ZoneNames::TABLE);
        put(players[1], "Test Rock", ZoneNames::HAND);
        Server_Card *spell = put(players[0], "Test Recoil", ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], spell, leaf), Response::RespOk);
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        return spell;
    }

    static int loreId()
    {
        return Server_Card::canonicalCounterId(Server_Card::normalizeCounterType(QStringLiteral("lore")));
    }

    bool hasGap(const char *code) const
    {
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            if (gap.code == QLatin1String(code)) {
                return true;
            }
        }
        return false;
    }

    /// How many triggers wait on @p player's stack.
    static int offers(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    /// The reason of the last CARD_PARTIALLY_RESOLVED notice @p ui received.
    static QString partialReason(const QuietUserInterface *ui)
    {
        QString reason;
        for (const GameEvent &event : ui->sent) {
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                reason = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return reason;
    }

    static Response::ResponseCode leave(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_LeaveGame::ext);
        GameEventStorage ges;
        return run(player, command, ges);
    }

    static Response::ResponseCode concede(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_Concede::ext);
        return run(player, command, ges);
    }

    /// Player 0 (with a Witness and a Bear) resolves Test Levy up to its sacrifice; player 2 has a Herald. The Snake
    /// that entered triggers both watchers, and neither is offered yet.
    void pauseLevyWithWatchers()
    {
        put(players[0], "Test Witness", ZoneNames::TABLE);
        put(players[2], "Test Herald", ZoneNames::TABLE);
        put(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(snakesOn(players[0]), 1);
        ASSERT_EQ(offers(players[0]), 0);
        ASSERT_EQ(offers(players[2]), 0);
    }

    /// Player 0 (with a Bear) returns @p sagaName from the graveyard with Test Raise, which stops at the sacrifice.
    Server_Card *pauseRaise(const QString &sagaName)
    {
        put(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *saga = put(players[0], sagaName, ZoneNames::GRAVE);
        Server_Card *spell = put(players[0], "Test Raise", ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], spell, saga), Response::RespOk);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        EXPECT_NE(game->getPendingResolve(), nullptr);
        Server_Card *back = named(players[0], ZoneNames::TABLE, sagaName);
        EXPECT_NE(back, nullptr);
        return back;
    }

    /// Player 0 (with two Bears) resolves Test Chronicle up to its sacrifice; returns the id of the Saga token it made.
    int pauseChronicle()
    {
        put(players[0], "Test Bear", ZoneNames::TABLE);
        put(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *spell = put(players[0], "Test Chronicle", ZoneNames::STACK);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        EXPECT_NE(game->getPendingResolve(), nullptr);
        for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (!card->getTokenScript().isEmpty()) {
                EXPECT_EQ(card->getCounter(loreId()), 1);
                return card->getId();
            }
        }
        ADD_FAILURE() << "no Saga token";
        return -1;
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(ResolvePauseTest, BounceThenOwnerDiscardsTheBouncedCard)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    EXPECT_TRUE(names(players[1], ZoneNames::TABLE).isEmpty()) << "the first part has happened";
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Leaf", "Test Rock"}));
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId());
    EXPECT_EQ(pending->spec.options.size(), 2);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"}) << "the spell waits on the stack";

    // Nothing else may resolve while the question is open.
    GameEventStorage other;
    Server_Card *levy = put(players[0], "Test Levy", ZoneNames::STACK);
    EXPECT_EQ(resolve(players[0], levy, other), Response::RespContextError);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(snakesOn(players[0]), 0);

    GameEventStorage done;
    ASSERT_EQ(answer(players[1], named(players[1], ZoneNames::HAND, "Test Leaf")->getId(), done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Recoil"});
    EXPECT_EQ(partialNotices(done), 0);
}

/// With one card in hand there is nothing to choose: the whole spell resolves at once.
/// The Cleanup ran before the question, so the old memory is gone when the chain remembers after the answer.
TEST_F(ResolvePauseTest, DeathtouchDamageStillKillsACreatureAfterAPause)
{
    startGame();
    Server_Card *snake = put(players[0], "Test Snake", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Rock", ZoneNames::HAND);
    put(players[0], "Test Leaf", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Piercing", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, snake), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bear->getDamage(), 1) << "the damage is marked before the pause";
    EXPECT_NE(named(players[1], ZoneNames::TABLE, "Test Bear"), nullptr) << "the lethal check waits for the last part";
    Server_Card *rock = named(players[0], ZoneNames::HAND, "Test Rock");
    ASSERT_NE(rock, nullptr);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], rock->getId(), done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(named(players[1], ZoneNames::TABLE, "Test Bear"), nullptr) << "Deathtouch remains lethal after the pause";
    EXPECT_NE(named(players[1], ZoneNames::GRAVE, "Test Bear"), nullptr);
}

TEST_F(ResolvePauseTest, ClearRememberedBeforeTheQuestionStillClearsAfterIt)
{
    startGame();
    Server_Card *archive = put(players[0], "Test Archive", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *old = put(players[0], "Test Rock", ZoneNames::EXILE);
    ASSERT_TRUE(archive && bear && old);
    put(players[0], "Test Witness", ZoneNames::TABLE);
    archive->setRemembered({old}, {}, true);

    GameCommand activate;
    auto *cmd = activate.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(archive->getId());
    cmd->set_ability_index(0);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], activate, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], players[0]->getZones().value(ZoneNames::STACK)->getCards().last(), ges),
              Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the new token is an option, so the sacrifice is asked";

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], bear->getId(), done), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(archive->isRememberedKnown());
    ASSERT_EQ(archive->getRememberedCards().size(), 1) << "only the card destroyed now, not the one cleared earlier";
    EXPECT_EQ(archive->getRememberedCards().first()->getName(), "Test Witness");
}

TEST_F(ResolvePauseTest, OnlyCardIsDiscardedWithoutAsking)
{
    startGame();
    Server_Card *leaf = put(players[1], "Test Leaf", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Recoil", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, leaf), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(names(players[1], ZoneNames::HAND).isEmpty());
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Recoil"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
}

TEST_F(ResolvePauseTest, TimeoutKeepsFirstPart)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage closed;
    game->closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), closed);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Leaf", "Test Rock"})) << "what ran stays";
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"}) << "left to finish by hand";
    EXPECT_EQ(partialNotices(closed), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk) << "the part that ran can be undone";
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
}

TEST_F(ResolvePauseTest, UndoAfterFinishRevertsAll)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], named(players[1], ZoneNames::HAND, "Test Leaf")->getId(), ges), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Rock"});
    EXPECT_TRUE(names(players[1], ZoneNames::GRAVE).isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
    EXPECT_FALSE(game->hasResolveHistory()) << "both parts were one undo unit";
}

/// The token made by the first part is a legal pick, and undo takes both parts back.
TEST_F(ResolvePauseTest, NewTokenMayBeSacrificed)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.options.size(), 2);
    int snakeId = -1;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        snakeId = card->getTokenScript().isEmpty() ? snakeId : card->getId();
    }
    ASSERT_EQ(answer(players[0], snakeId, ges), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Levy"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
}

TEST_F(ResolvePauseTest, ManualMoveMakesAnswerStale)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int rockId = named(players[1], ZoneNames::HAND, "Test Rock")->getId();
    ASSERT_EQ(moveByHand(players[1], ZoneNames::HAND, ZoneNames::EXILE, rockId), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "a hand move leaves the question open";
    GameEventStorage late;
    EXPECT_EQ(answer(players[1], rockId, late), Response::RespContextError);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "treated as unanswered";
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Leaf"}) << "nothing else was discarded";
    EXPECT_EQ(names(players[1], ZoneNames::EXILE), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
    EXPECT_EQ(partialNotices(late), 1);
}

TEST_F(ResolvePauseTest, OthersSeeNoOptions)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ges.sendToGame(game);
    for (int i = 0; i < 3; ++i) {
        const QList<ServerInfo_Prompt> prompts = promptsSentTo(uis[i]);
        ASSERT_EQ(prompts.size(), 1) << i;
        EXPECT_EQ(prompts.first().options_size(), i == 1 ? 2 : 0) << i;
        for (const char *hidden : {"Test Rock", "Test Leaf"}) {
            const bool shown = prompts.first().ShortDebugString().find(hidden) != std::string::npos;
            EXPECT_EQ(shown, i == 1) << i << hidden;
        }
    }
}

/// One batch of events has one private recipient: the caster's draw and the other player's question need two.
TEST_F(ResolvePauseTest, CastersDrawIsNotShownToTheDiscarder)
{
    startGame();
    put(players[1], "Test Rock", ZoneNames::HAND);
    Server_Card *leaf = put(players[1], "Test Leaf", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Study", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, leaf), Response::RespOk);
    for (auto *ui : uis) {
        ui->sent.clear();
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ges.sendToGame(game);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 3; ++i) {
        int cardsShown = 0;
        for (const GameEvent &event : uis[i]->sent) {
            if (event.HasExtension(Event_DrawCards::ext)) {
                cardsShown += event.GetExtension(Event_DrawCards::ext).cards_size();
            }
        }
        EXPECT_EQ(cardsShown, i == 0 ? 1 : 0) << i;
        const QList<ServerInfo_Prompt> prompts = promptsSentTo(uis[i]);
        ASSERT_EQ(prompts.size(), 1) << i;
        EXPECT_EQ(prompts.first().options_size(), i == 1 ? 2 : 0) << i;
    }
}

/// The token entering triggers the Witness, but its trigger goes on the stack only once the spell has finished.
TEST_F(ResolvePauseTest, TriggersWaitForTheLastPart)
{
    startGame();
    put(players[0], "Test Witness", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    const int bearId = bear->getId();
    Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(snakesOn(players[0]), 1);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "the spell has not finished resolving";
    ASSERT_EQ(answer(players[0], bearId, ges), Response::RespOk);
    EXPECT_NE(offerOn(players[0]), nullptr);
    EXPECT_EQ(names(players[0], ZoneNames::STACK).size(), 1) << "offered once";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "undo withdraws the trigger with the spell";
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), (QStringList{"Test Bear", "Test Witness"}));
}

/// Only the paused spell's own triggers wait: a hand move made meanwhile offers its trigger at once.
TEST_F(ResolvePauseTest, HandMoveWhileWaitingOffersItsTriggerAtOnce)
{
    startGame();
    put(players[0], "Test Witness", ZoneNames::TABLE);
    const int bearId = put(players[0], "Test Bear", ZoneNames::TABLE)->getId();
    const int secondId = put(players[0], "Test Bear", ZoneNames::HAND)->getId();
    Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(names(players[0], ZoneNames::STACK).size(), 1);
    ASSERT_EQ(moveByHand(players[0], ZoneNames::HAND, ZoneNames::TABLE, secondId), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::STACK).size(), 2) << "the spell and the second Bear's trigger";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], bearId, ges), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::STACK).size(), 2) << "the spell left and the token's trigger joined";
}

/// The caster may not start another resolve in the middle of this one, and undo takes back this one, not an earlier.
TEST_F(ResolvePauseTest, NothingElseResolvesOrIsUndoneWhilePaused)
{
    startGame();
    Server_Card *first = put(players[0], "Test Levy", ZoneNames::STACK); // an earlier resolve undo could reach
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], first, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr) << "its only creature was the token";
    ASSERT_TRUE(game->hasResolveHistory());
    Server_Card *other = put(players[0], "Test Levy", ZoneNames::STACK);
    recoilTheLeaf(ges);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    const int promptId = pending->promptId;
    EXPECT_EQ(resolve(players[0], other, ges), Response::RespContextError);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, promptId);
    EXPECT_EQ(snakesOn(players[0]), 0);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Levy"}) << "the earlier spell is untouched";
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Leaf", "Test Rock"}));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Levy"}) << "the earlier spell is untouched";
    EXPECT_TRUE(game->hasResolveHistory()) << "and can still be undone after";
}

/// The late sacrifice is redirected as an immediate one is.
TEST_F(ResolvePauseTest, SacrificeFollowsAGraveyardReplacement)
{
    startGame();
    put(players[0], "Test Barrow", ZoneNames::TABLE);
    const int bearId = put(players[0], "Test Bear", ZoneNames::TABLE)->getId();
    Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(answer(players[0], bearId, ges), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::EXILE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Levy"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(names(players[0], ZoneNames::EXILE).isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), (QStringList{"Test Barrow", "Test Bear"}));
}

/// The late discard is exiled instead, as an immediate one is.
TEST_F(ResolvePauseTest, DiscardFollowsAGraveyardReplacement)
{
    startGame();
    put(players[2], "Test Kiln", ZoneNames::TABLE);
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int rockId = named(players[1], ZoneNames::HAND, "Test Rock")->getId();
    GameEventStorage late;
    ASSERT_EQ(answer(players[1], rockId, late), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[1], ZoneNames::EXILE), QStringList{"Test Rock"});
    EXPECT_TRUE(names(players[1], ZoneNames::GRAVE).isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Recoil"});
    EXPECT_EQ(partialNotices(late), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(names(players[1], ZoneNames::EXILE).isEmpty());
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
}

/// Undo while the question is open takes the first part back and closes it; the spell can then be resolved again.
TEST_F(ResolvePauseTest, UndoWhileWaitingRevertsFirstPart)
{
    startGame();
    GameEventStorage ges;
    Server_Card *spell = recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int spellId = spell->getId();
    EXPECT_EQ(undoResolve(players[1]), Response::RespFunctionNotAllowed) << "only the caster or a judge";
    ASSERT_NE(game->getPendingResolve(), nullptr);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
    EXPECT_FALSE(game->hasResolveHistory()) << "nothing is left to undo";
    EXPECT_FALSE(hasGap("pick:unanswered")) << "taken back, not left to finish by hand";

    // It still has its target, so it can be resolved again.
    Server_Card *again = players[0]->getZones().value(ZoneNames::STACK)->getCard(spellId);
    ASSERT_NE(again, nullptr);
    ASSERT_EQ(resolve(players[0], again, ges), Response::RespOk);
    EXPECT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Leaf", "Test Rock"}));
}

/// Undo while waiting closes the question for the clients and reaches finishPausedResolve, and the
/// reconcile resyncs the restored board.
TEST_F(ResolvePauseTest, UndoWhileWaitingClosesThePromptForClients)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int promptId = game->getPendingResolve()->promptId;
    for (auto *ui : uis) {
        ui->sent.clear();
    }

    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    GameEventStorage undoGes;
    ResponseContainer rc(0);
    ASSERT_EQ(run(players[0], command, undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    int closed = 0;
    int states = 0;
    for (const GameEvent &event : uis[0]->sent) {
        if (event.HasExtension(Event_PromptClosed::ext)) {
            const auto &closedEvent = event.GetExtension(Event_PromptClosed::ext);
            if (closedEvent.prompt_id() == promptId) {
                ++closed;
                EXPECT_EQ(closedEvent.reason(), Event_PromptClosed::CANCELLED);
            }
        }
        if (event.HasExtension(Event_GameStateChanged::ext)) {
            ++states;
        }
    }
    EXPECT_EQ(closed, 1) << "the clients must be told the question closed";
    EXPECT_EQ(states, 1) << "the paused undo must resync the clients";

    // The old question is gone: its answer is refused rather than left on screen.
    GameCommand lateCommand;
    auto *late = lateCommand.MutableExtension(Command_PromptResponse::ext);
    late->set_prompt_id(promptId);
    late->add_option(0);
    GameEventStorage lateGes;
    ResponseContainer lateRc(0);
    EXPECT_NE(players[1]->processGameCommand(lateCommand, lateRc, lateGes), Response::RespOk);
}

TEST_F(ResolvePauseTest, UndoWhileWaitingTakesBackTheDraw)
{
    startGame();
    put(players[1], "Test Rock", ZoneNames::HAND);
    Server_Card *leaf = put(players[1], "Test Leaf", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Study", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, leaf), Response::RespOk);
    const int library = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(names(players[0], ZoneNames::HAND).size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(names(players[0], ZoneNames::HAND).isEmpty());
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Leaf"});
}

TEST_F(ResolvePauseTest, UndoWhileWaitingDropsHeldTriggers)
{
    startGame();
    pauseLevyWithWatchers();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(snakesOn(players[0]), 0);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_EQ(offers(players[2]), 0);
    // Nor do they turn up with the next command.
    ASSERT_EQ(moveByHand(players[0], ZoneNames::TABLE, ZoneNames::EXILE,
                         named(players[0], ZoneNames::TABLE, "Test Bear")->getId()),
              Response::RespOk);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_EQ(offers(players[2]), 0);
}

/// The first part can't be taken back once its card was moved on by hand: nothing changes, the question stays.
TEST_F(ResolvePauseTest, UndoWhileWaitingAfterHandMoveRefusesAndKeepsThePrompt)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int promptId = game->getPendingResolve()->promptId;
    ASSERT_EQ(moveByHand(players[1], ZoneNames::HAND, ZoneNames::EXILE,
                         named(players[1], ZoneNames::HAND, "Test Leaf")->getId()),
              Response::RespOk);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, promptId);
    EXPECT_TRUE(hasGap("refused:undo"));
    EXPECT_EQ(names(players[1], ZoneNames::EXILE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[1], ZoneNames::HAND), (QStringList{"Test Bear", "Test Rock"}));
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
    ASSERT_EQ(answer(players[1], named(players[1], ZoneNames::HAND, "Test Rock")->getId(), ges), Response::RespOk)
        << "the question can still be answered";
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Recoil"});
}

TEST_F(ResolvePauseTest, ResponderLeaves)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(leave(players[1]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"}) << "left to the caster";
    // Undo entries name cards of the player who left, and those are deleted, so the history goes too.
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(partialReason(uis[0]).contains("stays on the stack")) << partialReason(uis[0]).toStdString();
}

TEST_F(ResolvePauseTest, ResponderConcedes)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(concede(players[1], done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(partialNotices(done), 1);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
}

/// The host kicks the player who was asked.
TEST_F(ResolvePauseTest, ResponderIsKicked)
{
    startGame();
    GameEventStorage ges;
    recoilTheLeaf(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameCommand command;
    command.MutableExtension(Command_KickFromGame::ext)->set_player_id(players[1]->getPlayerId());
    ASSERT_EQ(run(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->hasResolveHistory()) << "#3687: a kicked player's cards are deleted, so the history goes too";
    EXPECT_FALSE(partialReason(uis[0]).isEmpty());
}

/// CR 800.4a: the triggers of the player who left are gone, those of the others go on the stack.
TEST_F(ResolvePauseTest, CasterLeavesFlushesTheOthersTriggers)
{
    startGame();
    pauseLevyWithWatchers();
    uis[0]->sent.clear();
    ASSERT_EQ(leave(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(offers(players[2]), 1);
    EXPECT_TRUE(partialReason(uis[2]).contains("left with its caster")) << partialReason(uis[2]).toStdString();
    int offered = 0;
    for (const GameEvent &event : uis[2]->sent) {
        offered +=
            event.HasExtension(Event_GameLogNotice::ext) &&
                    event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::TRIGGER_OFFERED
                ? 1
                : 0;
    }
    EXPECT_EQ(offered, 1) << "the caster's own trigger was not offered";
}

TEST_F(ResolvePauseTest, CasterConcedesFlushesTheOthersTriggers)
{
    startGame();
    pauseLevyWithWatchers();
    GameEventStorage done;
    ASSERT_EQ(concede(players[0], done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(offers(players[2]), 1);
    EXPECT_EQ(notices(done, Event_GameLogNotice::TRIGGER_OFFERED), 1) << "the caster's own trigger was not offered";
    EXPECT_EQ(partialNotices(done), 1);
}

/// Somebody else leaving changes nothing for the question, and takes only their own trigger along. The resolve's
/// undo must not name the zones of the player who is gone.
TEST_F(ResolvePauseTest, BystanderLeavesKeepsThePrompt)
{
    startGame();
    pauseLevyWithWatchers();
    ASSERT_EQ(leave(players[2]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], named(players[0], ZoneNames::TABLE, "Test Bear")->getId(), ges), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 1);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), (QStringList{"Test Bear", "Test Levy"}));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), (QStringList{"Test Bear", "Test Witness"}));
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
    EXPECT_TRUE(names(players[0], ZoneNames::GRAVE).isEmpty());
    EXPECT_EQ(snakesOn(players[0]), 0);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_FALSE(game->hasResolveHistory());
}

/// The same when the bystander concedes: their zones are deleted while the question is still open.
TEST_F(ResolvePauseTest, BystanderConcedesKeepsThePrompt)
{
    startGame();
    pauseLevyWithWatchers();
    GameEventStorage done;
    ASSERT_EQ(concede(players[2], done), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], named(players[0], ZoneNames::TABLE, "Test Bear")->getId(), ges), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 1);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), (QStringList{"Test Bear", "Test Levy"}));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), (QStringList{"Test Bear", "Test Witness"}));
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
    EXPECT_TRUE(names(players[0], ZoneNames::GRAVE).isEmpty());
    EXPECT_EQ(snakesOn(players[0]), 0);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_FALSE(game->hasResolveHistory());
}

/// A bystander leaving while the sacrifice question waits does not make the token the first part made part of the
/// undo's start: sacrificing it and undoing leaves no Snake behind.
TEST_F(ResolvePauseTest, BystanderLeavingAndTheMadeTokenIsSacrificed)
{
    for (const bool bystanderConcedes : {false, true}) {
        SCOPED_TRACE(bystanderConcedes);
        startGame();
        pauseLevyWithWatchers();
        if (bystanderConcedes) {
            GameEventStorage done;
            ASSERT_EQ(concede(players[2], done), Response::RespOk);
        } else {
            ASSERT_EQ(leave(players[2]), Response::RespOk);
        }
        ASSERT_NE(game->getPendingResolve(), nullptr);
        int snakeId = -1;
        for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (!card->getTokenScript().isEmpty()) {
                snakeId = card->getId();
            }
        }
        ASSERT_GE(snakeId, 0);
        GameEventStorage ges;
        ASSERT_EQ(answer(players[0], snakeId, ges), Response::RespOk);
        EXPECT_EQ(snakesOn(players[0]), 0);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(names(players[0], ZoneNames::TABLE), (QStringList{"Test Bear", "Test Witness"}));
        EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
        EXPECT_TRUE(names(players[0], ZoneNames::GRAVE).isEmpty());
        EXPECT_EQ(snakesOn(players[0]), 0);
        EXPECT_EQ(offers(players[0]), 0);
        delete game;
        game = nullptr;
    }
}

/// Undoing the resolve after a bystander left also takes back the draw from the turn history.
TEST_F(ResolvePauseTest, BystanderLeavingAndTheDrawIsTakenBackFromTheTurnHistory)
{
    for (const bool bystanderConcedes : {false, true}) {
        SCOPED_TRACE(bystanderConcedes);
        startGame();
        Server_Card *rock = put(players[0], "Test Rock", ZoneNames::TABLE);
        Server_Card *spell = put(players[0], "Test Study", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, rock), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        EXPECT_EQ(game->getTurnHistory()->drawn.value(players[0]->getPlayerId()), 1);
        if (bystanderConcedes) {
            GameEventStorage done;
            ASSERT_EQ(concede(players[2], done), Response::RespOk);
        } else {
            ASSERT_EQ(leave(players[2]), Response::RespOk);
        }
        ASSERT_NE(game->getPendingResolve(), nullptr);
        int drawnId = -1;
        for (const Server_Card *card : players[0]->getZones().value(ZoneNames::HAND)->getCards()) {
            if (card->getName() != QLatin1String("Test Rock")) {
                drawnId = card->getId();
            }
        }
        ASSERT_GE(drawnId, 0);
        GameEventStorage answerGes;
        ASSERT_EQ(answer(players[0], drawnId, answerGes), Response::RespOk);
        EXPECT_EQ(game->getTurnHistory()->drawn.value(players[0]->getPlayerId()), 1);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(game->getTurnHistory()->drawn.value(players[0]->getPlayerId(), 0), 0);
        EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Rock"});
        EXPECT_TRUE(names(players[0], ZoneNames::HAND).isEmpty());
        EXPECT_TRUE(names(players[0], ZoneNames::GRAVE).isEmpty());
        EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Study"});
        delete game;
        game = nullptr;
    }
}

/// A stolen creature that comes back when the bystander leaves is neither changed nor added by the spell's undo.
TEST_F(ResolvePauseTest, BystanderLeavingKeepsAStolenCreatureTheSpellDidNotAdd)
{
    for (const bool bystanderConcedes : {false, true}) {
        SCOPED_TRACE(bystanderConcedes);
        startGame();
        Server_Card *stolen = put(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *other = put(players[0], "Test Ogre", ZoneNames::TABLE);
        Server_Card *aura = put(players[2], "Test Mind Aura", ZoneNames::TABLE);
        ASSERT_NE(stolen, nullptr);
        ASSERT_NE(other, nullptr);
        ASSERT_NE(aura, nullptr);
        ASSERT_EQ(attachCard(players[2], aura, stolen), Response::RespOk);
        GameEventStorage attachGes;
        game->recomputeStatics(attachGes);
        ASSERT_EQ(stolen->getZone(), players[2]->getZones().value(ZoneNames::TABLE));
        Server_Card *spell = put(players[0], "Test Levy", ZoneNames::STACK);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        if (bystanderConcedes) {
            GameEventStorage done;
            ASSERT_EQ(concede(players[2], done), Response::RespOk);
        } else {
            ASSERT_EQ(leave(players[2]), Response::RespOk);
        }
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(stolen->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
        GameEventStorage answerGes;
        ASSERT_EQ(answer(players[0], other->getId(), answerGes), Response::RespOk);
        ASSERT_EQ(snakesOn(players[0]), 1);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(named(players[0], ZoneNames::TABLE, "Test Bear"), stolen)
            << "the returned creature must not be taken away with what the spell added";
        EXPECT_NE(named(players[0], ZoneNames::TABLE, "Test Ogre"), nullptr);
        EXPECT_EQ(snakesOn(players[0]), 0);
        EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Levy"});
        EXPECT_TRUE(names(players[0], ZoneNames::GRAVE).isEmpty());
        delete game;
        game = nullptr;
    }
}

/// A returned stolen creature the spell's second part changed stays on the battlefield when the resolve is undone.
TEST_F(ResolvePauseTest, BystanderLeavingKeepsAStolenCreatureTheSpellChanged)
{
    for (const bool bystanderConcedes : {false, true}) {
        SCOPED_TRACE(bystanderConcedes);
        startGame();
        Server_Card *crawler = put(players[0], "Test Crawler", ZoneNames::TABLE);
        Server_Card *aura = put(players[2], "Test Mind Aura", ZoneNames::TABLE);
        ASSERT_NE(crawler, nullptr);
        ASSERT_NE(aura, nullptr);
        for (int i = 0; i < 3; ++i) {
            put(players[2], "Test Rock", ZoneNames::HAND);
        }
        for (int i = 0; i < 2; ++i) {
            put(players[0], "Test Rock", ZoneNames::HAND);
        }
        ASSERT_EQ(attachCard(players[2], aura, crawler), Response::RespOk);
        GameEventStorage attachGes;
        game->recomputeStatics(attachGes);
        ASSERT_EQ(crawler->getZone(), players[2]->getZones().value(ZoneNames::TABLE));
        Server_Card *target = put(players[1], "Test Ogre", ZoneNames::TABLE);
        Server_Card *spell = put(players[0], "Test Command", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), 4);
        if (bystanderConcedes) {
            GameEventStorage done;
            ASSERT_EQ(concede(players[2], done), Response::RespOk);
        } else {
            ASSERT_EQ(leave(players[2]), Response::RespOk);
        }
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(crawler->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
        GameEventStorage answerGes;
        ASSERT_EQ(answerMany(players[0], {0, 1}, answerGes), Response::RespOk);
        ASSERT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), 2);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(named(players[0], ZoneNames::TABLE, "Test Crawler"), crawler)
            << "the returned creature the spell changed must stay on the battlefield";
        EXPECT_EQ(names(players[0], ZoneNames::HAND), (QStringList{"Test Rock", "Test Rock"}));
        EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Command"});
        EXPECT_TRUE(names(players[0], ZoneNames::GRAVE).isEmpty());
        delete game;
        game = nullptr;
    }
}

/// Undo while the discard question waits takes the first part back even when a bystander left in between.
TEST_F(ResolvePauseTest, BystanderLeavingAndUndoWhileWaitingTakesBackTheFirstPart)
{
    for (const bool bystanderConcedes : {false, true}) {
        SCOPED_TRACE(bystanderConcedes);
        startGame();
        Server_Card *creature = put(players[2], "Test Ogre", ZoneNames::TABLE);
        put(players[0], "Test Rock", ZoneNames::HAND);
        put(players[0], "Test Rock", ZoneNames::HAND);
        Server_Card *spell = put(players[0], "Test Command", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, creature), Response::RespOk);
        const int deckBefore = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        EXPECT_EQ(creature->getDamage(), 2);
        EXPECT_EQ(names(players[0], ZoneNames::HAND).size(), 4);
        EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), deckBefore - 2);
        if (bystanderConcedes) {
            GameEventStorage done;
            ASSERT_EQ(concede(players[2], done), Response::RespOk);
        } else {
            ASSERT_EQ(leave(players[2]), Response::RespOk);
        }
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(names(players[0], ZoneNames::HAND), (QStringList{"Test Rock", "Test Rock"}));
        EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), deckBefore);
        EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Command"});
        EXPECT_TRUE(names(players[0], ZoneNames::GRAVE).isEmpty());
        delete game;
        game = nullptr;
    }
}

TEST_F(ResolvePauseTest, TimeoutFlushesHeldTriggersOnce)
{
    startGame();
    pauseLevyWithWatchers();
    GameEventStorage closed;
    game->closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), closed);
    EXPECT_EQ(offers(players[0]), 1);
    EXPECT_EQ(offers(players[2]), 1);
    EXPECT_TRUE(hasGap("pick:unanswered"));
    ASSERT_EQ(moveByHand(players[1], ZoneNames::DECK, ZoneNames::EXILE, 0), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 1) << "not again with the next command";
    EXPECT_EQ(offers(players[2]), 1);
    // Player 1's hand move is an undo entry of its own on top of the resolve; player 0's undo would only ask
    // them to approve rewinding it, so player 1 takes it back first.
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 0) << "withdrawn with the part that ran";
    EXPECT_EQ(offers(players[2]), 0);
    EXPECT_EQ(snakesOn(players[0]), 0);
}

TEST_F(ResolvePauseTest, CancelFlushesHeldTriggersOnce)
{
    startGame();
    pauseLevyWithWatchers();
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(game->getPendingResolve()->promptId);
    cmd->set_cancel(true);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(partialNotices(ges), 1);
    EXPECT_EQ(offers(players[0]), 1);
    EXPECT_EQ(offers(players[2]), 1);
    EXPECT_EQ(snakesOn(players[0]), 1) << "what ran stays";
    EXPECT_NE(named(players[0], ZoneNames::STACK, "Test Levy"), nullptr);
}

/// State-based actions follow a hand move as always: they are not held with the question.
TEST_F(ResolvePauseTest, HandMoveWhileWaitingRunsStateChecks)
{
    startGame();
    pauseLevyWithWatchers();
    const int huskId = put(players[1], "Test Husk", ZoneNames::HAND)->getId();
    ASSERT_EQ(moveByHand(players[1], ZoneNames::HAND, ZoneNames::TABLE, huskId), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Husk"}) << "toughness 0";
    EXPECT_NE(game->getPendingResolve(), nullptr);
}

/// The turn can be passed by hand while the question is open: it stays open and nothing held is lost.
TEST_F(ResolvePauseTest, TurnEndsWhileWaiting)
{
    startGame();
    pauseLevyWithWatchers();
    const int active = game->turn().getActivePlayer();
    game->turn().nextTurn();
    ASSERT_NE(game->turn().getActivePlayer(), active);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(offers(players[0]), 0);
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], named(players[0], ZoneNames::TABLE, "Test Bear")->getId(), ges), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 1);
    EXPECT_EQ(offers(players[2]), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), (QStringList{"Test Bear", "Test Witness"}));
}

/// The last opponent concedes while the caster is being asked: the game is over and so is the question.
TEST_F(ResolvePauseTest, GameEndsByConcessionWhileWaiting)
{
    startGame();
    pauseLevyWithWatchers();
    GameEventStorage ges;
    ASSERT_EQ(concede(players[1], ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "two players are still playing";
    GameEventStorage last;
    ASSERT_EQ(concede(players[2], last), Response::RespOk);
    ASSERT_FALSE(game->getGameStarted());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->hasResolveHistory()) << "no record of a game that is over";
    EXPECT_EQ(partialNotices(last), 0);
    EXPECT_EQ(notices(last, Event_GameLogNotice::TRIGGER_OFFERED), 0);
}

TEST_F(ResolvePauseTest, GameEndsByLeavingWhileWaiting)
{
    startGame();
    pauseLevyWithWatchers();
    ASSERT_EQ(leave(players[1]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    uis[0]->sent.clear();
    ASSERT_EQ(leave(players[2]), Response::RespOk);
    ASSERT_FALSE(game->getGameStarted());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_TRUE(std::any_of(uis[0]->sent.cbegin(), uis[0]->sent.cend(), [](const GameEvent &event) {
        return event.HasExtension(Event_PromptClosed::ext);
    })) << "the client is told";
}

TEST_F(ResolvePauseTest, GameEndsByKickWhileWaiting)
{
    startGame();
    pauseLevyWithWatchers();
    for (int i : {1, 2}) {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        GameCommand command;
        command.MutableExtension(Command_KickFromGame::ext)->set_player_id(players[i]->getPlayerId());
        GameEventStorage ges;
        ASSERT_EQ(run(players[0], command, ges), Response::RespOk);
    }
    ASSERT_FALSE(game->getGameStarted());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

/// A Saga the first part returned has its lore counter at once; the chapter waits for the spell to finish.
TEST_F(ResolvePauseTest, SagaChapterWaitsForTheLastPart)
{
    startGame();
    Server_Card *saga = pauseRaise("Test Saga");
    EXPECT_EQ(saga->getCounter(loreId()), 1);
    EXPECT_EQ(offers(players[0]), 0);
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], named(players[0], ZoneNames::TABLE, "Test Bear")->getId(), ges), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 0) << "withdrawn with the spell";
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Saga"});
}

/// The chapter triggered before the Saga was sacrificed, so it still goes on the stack.
TEST_F(ResolvePauseTest, SacrificedSagaStillOffersItsChapter)
{
    startGame();
    const int sagaId = pauseRaise("Test Saga")->getId();
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], sagaId, ges), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), (QStringList{"Test Raise", "Test Saga"}));
    ASSERT_EQ(offers(players[0]), 1);
    EXPECT_EQ(resolve(players[0], offerOn(players[0]), ges), Response::RespOk) << "the chapter runs from the graveyard";
    EXPECT_EQ(offers(players[0]), 0);
}

TEST_F(ResolvePauseTest, UndoWhileWaitingDropsTheSagaChapter)
{
    startGame();
    pauseRaise("Test Saga");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Saga"});
    EXPECT_EQ(offers(players[0]), 0);
}

TEST_F(ResolvePauseTest, ReadAheadChoiceWaitsForTheLastPart)
{
    startGame();
    Server_Card *saga = pauseRaise("Test Ahead");
    EXPECT_EQ(saga->getCounter(loreId()), 0);
    EXPECT_EQ(offers(players[0]), 0);
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], named(players[0], ZoneNames::TABLE, "Test Bear")->getId(), ges), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 1);
}

/// A token ceases to exist, and an offer from it could not be resolved: its chapter is left to the player.
TEST_F(ResolvePauseTest, SacrificedSagaTokenLeavesItsChapterToThePlayer)
{
    startGame();
    const int tokenId = pauseChronicle();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], tokenId, done), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_TRUE(hasGap("trigger:chapter-source-gone"));
    EXPECT_EQ(notices(done, Event_GameLogNotice::RESOLVE_REFUSED), 1);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Chronicle"}) << "the spell itself finished";
}

/// The same when it is moved away by hand while the question is open.
TEST_F(ResolvePauseTest, VanishedSagaTokenLeavesItsChapterToThePlayer)
{
    startGame();
    const int tokenId = pauseChronicle();
    ASSERT_EQ(moveByHand(players[0], ZoneNames::TABLE, ZoneNames::EXILE, tokenId), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], named(players[0], ZoneNames::TABLE, "Test Bear")->getId(), done), Response::RespOk);
    EXPECT_EQ(offers(players[0]), 0);
    EXPECT_TRUE(hasGap("trigger:chapter-source-gone"));
    EXPECT_EQ(notices(done, Event_GameLogNotice::RESOLVE_REFUSED), 1);
}

/// A Charm's second mode is a pick that follows the first mode's token; the chain pauses for the pick once the
/// token exists (Lorehold Command's shape) instead of the pick being left manual.
TEST_F(ResolvePauseTest, CharmModesPickAfterTheTokenModeHasRun)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Twofold", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *modes = game->getPendingResolve();
    ASSERT_NE(modes, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(modes->promptId);
    cmd->add_option(0);
    cmd->add_option(1);
    GameEventStorage chosen;
    ASSERT_EQ(run(players[0], command, chosen), Response::RespOk);
    const PendingResolve *pick = game->getPendingResolve();
    ASSERT_NE(pick, nullptr) << "the sacrifice is asked once the token is made";
    EXPECT_EQ(snakesOn(players[0]), 1);
    EXPECT_EQ(pick->spec.options.size(), 2) << "the Bear and the new Snake";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], named(players[0], ZoneNames::TABLE, "Test Bear")->getId(), done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(snakesOn(players[0]), 1);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), (QStringList{"Test Bear", "Test Twofold"}));
}

/// The same for a pick on the link after a Charm whose number of modes is counted and whose modes may be repeated.
TEST_F(ResolvePauseTest, ALinkAfterRepeatedCharmModesPicksAfterTheyHaveRun)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Manifold", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *modes = game->getPendingResolve();
    ASSERT_NE(modes, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(modes->promptId);
    cmd->add_option(0);
    cmd->add_option(0);
    GameEventStorage chosen;
    ASSERT_EQ(run(players[0], command, chosen), Response::RespOk);
    const PendingResolve *pick = game->getPendingResolve();
    ASSERT_NE(pick, nullptr) << "the sacrifice is asked once both tokens are made";
    EXPECT_EQ(snakesOn(players[0]), 2);
    EXPECT_EQ(pick->spec.options.size(), 3) << "the Bear and both Snakes";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], named(players[0], ZoneNames::TABLE, "Test Bear")->getId(), done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), (QStringList{"Test Bear", "Test Manifold"}));
}

/// Drown in Sorrow shape: opponent tapping a land while scry is paused triggers SBAs killing 2/2s. Undo must not wedge
/// either after answering the scry or while the scry is still open.
TEST_F(ResolvePauseTest, DrownPauseOpponentTapTriggersSbaThenUndoWorks)
{
    const auto tapLand = [this](Server_Player *player, Server_Card *land) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(land->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value("1");
        GameEventStorage ges;
        ASSERT_EQ(run(player, command, ges), Response::RespOk);
    };

    // (1) Answer scry, then undo.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    Server_Card *land = put(players[1], "Test Land", ZoneNames::TABLE);
    Server_Card *drown = put(players[0], "Test Drown", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], drown, ges), Response::RespOk);
    const PendingResolve *scry = game->getPendingResolve();
    ASSERT_NE(scry, nullptr);
    EXPECT_EQ(ogre->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(bear->getPT(), QStringLiteral("0/0"));
    tapLand(players[1], land);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::GRAVE));
    GameCommand keepTop;
    auto *resp = keepTop.MutableExtension(Command_PromptResponse::ext);
    resp->set_prompt_id(scry->promptId);
    ASSERT_EQ(run(players[0], keepTop, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(drown->getZone(), players[0]->getZones().value(ZoneNames::GRAVE));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(drown->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    EXPECT_EQ(ogre->getPT(), QStringLiteral("5/5"));
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::GRAVE));

    // (2) Undo while the scry is still open.
    delete game;
    startGame();
    bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    land = put(players[1], "Test Land", ZoneNames::TABLE);
    drown = put(players[0], "Test Drown", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], drown, ges2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    tapLand(players[1], land);
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::GRAVE));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(drown->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    EXPECT_EQ(ogre->getPT(), QStringLiteral("5/5"));
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::GRAVE));
}

/// Opponent manually moving a creature during a paused resolve leaves no undo entry underneath, so the paused
/// resolve drops that moved card from its delta while still refusing post-resolve moves.
TEST_F(ResolvePauseTest, DrownPauseOpponentManualMoveThenUndoWorksAndPostResolveMoveStillRefuses)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    Server_Card *drown = put(players[0], "Test Drown", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], drown, ges), Response::RespOk);
    const PendingResolve *scry = game->getPendingResolve();
    ASSERT_NE(scry, nullptr);
    ASSERT_EQ(moveByHand(players[1], ZoneNames::TABLE, ZoneNames::EXILE, bear->getId()), Response::RespOk);
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::EXILE));
    GameCommand keepTop;
    auto *resp = keepTop.MutableExtension(Command_PromptResponse::ext);
    resp->set_prompt_id(scry->promptId);
    ASSERT_EQ(run(players[0], keepTop, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    // Moving the surviving ogre *after* the resolve finishes (outside undo history) must still refuse undo cleanly.
    CardToMove moveOgre;
    moveOgre.set_card_id(ogre->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[1]->moveCard(moveGes, players[1]->getZones().value(ZoneNames::TABLE), {&moveOgre},
                                   players[1]->getZones().value(ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);

    // Without that post-resolve move, undoing the resolved spell succeeds even though the bear moved during the pause.
    delete game;
    startGame();
    bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    drown = put(players[0], "Test Drown", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], drown, ges2), Response::RespOk);
    scry = game->getPendingResolve();
    ASSERT_NE(scry, nullptr);
    ASSERT_EQ(moveByHand(players[1], ZoneNames::TABLE, ZoneNames::EXILE, bear->getId()), Response::RespOk);
    GameCommand keepTop2;
    auto *resp2 = keepTop2.MutableExtension(Command_PromptResponse::ext);
    resp2->set_prompt_id(scry->promptId);
    ASSERT_EQ(run(players[0], keepTop2, ges2), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(drown->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    EXPECT_EQ(ogre->getPT(), QStringLiteral("5/5"));
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::EXILE));
}

/// An arrow in the paused resolve's delta that named a card moved by another player during the pause must be dropped
/// when rebasing the delta so undo does not wedge on "a card named by an arrow has moved since this resolve".
TEST_F(ResolvePauseTest, RecoilPauseOpponentMovesArrowTargetThenUndoWorks)
{
    startGame();
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Leaf", ZoneNames::HAND);
    Command_CreateArrow tableArrow;
    tableArrow.set_start_player_id(players[1]->getPlayerId());
    tableArrow.set_start_zone(ZoneNames::TABLE);
    tableArrow.set_start_card_id(rock->getId());
    tableArrow.set_target_player_id(players[1]->getPlayerId());
    tableArrow.set_target_zone(ZoneNames::TABLE);
    tableArrow.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(tableArrow, rc, arrowGes), Response::RespOk);
    ASSERT_EQ(players[0]->getArrows().size(), 1);

    Server_Card *recoil = put(players[0], "Test Recoil", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], recoil, rock), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], recoil, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(rock->getZone(), players[1]->getZones().value(ZoneNames::HAND));

    ASSERT_EQ(moveByHand(players[1], ZoneNames::TABLE, ZoneNames::EXILE, bear->getId()), Response::RespOk);
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::EXILE));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(recoil->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    EXPECT_EQ(rock->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::EXILE));
    for (const Server_Arrow *remaining : players[0]->getArrows()) {
        EXPECT_NE(remaining->getStartCard(), bear);
        EXPECT_NE(remaining->getTargetItem(), static_cast<Server_ArrowTarget *>(bear));
    }
}

/// Control change on the battlefield keeps the same object (CR 400.7, zoneChanges unchanged), so attaching Control
/// Magic during a paused resolve must not drop the creature from the resolve's delta: undoing clears its damage while
/// keeping the control change intact.
TEST_F(ResolvePauseTest, ScorchPauseOpponentAttachesControlMagicThenUndoClearsDamage)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *aura = put(players[1], "Test Mind Aura", ZoneNames::TABLE);
    Server_Card *scorch = put(players[0], "Test Scorch", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], scorch, ges), Response::RespOk);
    const PendingResolve *scry = game->getPendingResolve();
    ASSERT_NE(scry, nullptr);
    EXPECT_EQ(ogre->getDamage(), 2);

    GameCommand attachCmd;
    auto *attach = attachCmd.MutableExtension(Command_AttachCard::ext);
    attach->set_start_zone(ZoneNames::TABLE);
    attach->set_card_id(aura->getId());
    attach->set_target_player_id(players[0]->getPlayerId());
    attach->set_target_zone(ZoneNames::TABLE);
    attach->set_target_card_id(ogre->getId());
    GameEventStorage attachGes;
    ASSERT_EQ(run(players[1], attachCmd, attachGes), Response::RespOk);
    EXPECT_EQ(ogre->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(aura->getParentCard(), ogre);

    GameCommand keepTop;
    auto *resp = keepTop.MutableExtension(Command_PromptResponse::ext);
    resp->set_prompt_id(scry->promptId);
    ASSERT_EQ(run(players[0], keepTop, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(scorch->getZone(), players[0]->getZones().value(ZoneNames::GRAVE));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(scorch->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    EXPECT_EQ(ogre->getDamage(), 0);
    EXPECT_EQ(ogre->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(aura->getParentCard(), ogre);
}

/// Drown in Sorrow shape with Command_TapForMana: tapping a Forest for mana while scry is paused must open an undo
/// scope so SBAs and paused-resolve rebasing treat it as the opponent's command, letting both the spell and the death
/// record undo cleanly.
TEST_F(ResolvePauseTest, DrownPauseOpponentTapForManaTriggersSbaThenUndoBothWorks)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = put(players[1], "Test Ogre", ZoneNames::TABLE);
    Server_Card *land = put(players[1], "Test Land", ZoneNames::TABLE);
    Server_Card *drown = put(players[0], "Test Drown", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], drown, ges), Response::RespOk);
    const PendingResolve *scry = game->getPendingResolve();
    ASSERT_NE(scry, nullptr);
    EXPECT_EQ(ogre->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(bear->getPT(), QStringLiteral("0/0"));

    GameCommand tapCmd;
    auto *tap = tapCmd.MutableExtension(Command_TapForMana::ext);
    tap->set_zone(ZoneNames::TABLE);
    tap->set_card_id(land->getId());
    GameEventStorage tapGes;
    ASSERT_EQ(run(players[1], tapCmd, tapGes), Response::RespOk);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::GRAVE));

    GameCommand keepTop;
    auto *resp = keepTop.MutableExtension(Command_PromptResponse::ext);
    resp->set_prompt_id(scry->promptId);
    ASSERT_EQ(run(players[0], keepTop, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(drown->getZone(), players[0]->getZones().value(ZoneNames::GRAVE));

    // First undo takes back Test Drown, leaving the bear in the graveyard.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(drown->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    EXPECT_EQ(ogre->getPT(), QStringLiteral("5/5"));
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::GRAVE));

    // Second undo takes back the death record created by SBAs after Command_TapForMana.
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
}

/// Removing a card from either battlefield while damaging a creature that changes controller during the pause must
/// neither duplicate that creature in its old battlefield nor drop it from its new battlefield on undo.
TEST_F(ResolvePauseTest, PopScorchPauseOpponentStealsDamagedOgreNoDuplicationOrDrop)
{
    const auto attachMindAura = [this](Server_Player *stealer, Server_Card *aura, Server_Player *owner,
                                       Server_Card *target) {
        GameCommand attachCmd;
        auto *attach = attachCmd.MutableExtension(Command_AttachCard::ext);
        attach->set_start_zone(ZoneNames::TABLE);
        attach->set_card_id(aura->getId());
        attach->set_target_player_id(owner->getPlayerId());
        attach->set_target_zone(ZoneNames::TABLE);
        attach->set_target_card_id(target->getId());
        GameEventStorage attachGes;
        ASSERT_EQ(run(stealer, attachCmd, attachGes), Response::RespOk);
    };

    // (1) Duplication shape: destroyed Bear leaves p0/TABLE while Ogre moves p0/TABLE -> p1/TABLE during pause.
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *aura = put(players[1], "Test Mind Aura", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pop Scorch", ZoneNames::STACK);
    const auto resolveReason = [](const GameEventStorage &events) {
        QStringList out;
        for (const auto *item : events.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                out.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
        return out.join(QStringLiteral(" | ")).toStdString();
    };
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << resolveReason(ges);
    const PendingResolve *scry = game->getPendingResolve();
    ASSERT_NE(scry, nullptr);
    EXPECT_EQ(bear->getZone(), players[0]->getZones().value(ZoneNames::GRAVE));
    EXPECT_EQ(ogre->getDamage(), 2);

    attachMindAura(players[1], aura, players[0], ogre);
    EXPECT_EQ(ogre->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    const QPair<int, int> coordsAfterSteal{ogre->getX(), ogre->getY()};

    GameCommand keepTop;
    keepTop.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(scry->promptId);
    ASSERT_EQ(run(players[0], keepTop, ges), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(spell->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    EXPECT_EQ(ogre->getDamage(), 0);
    EXPECT_EQ(bear->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(ogre->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(aura->getParentCard(), ogre);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().count(ogre), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().count(ogre), 1);
    EXPECT_EQ((QPair<int, int>{ogre->getX(), ogre->getY()}), coordsAfterSteal);

    // (2) Disappearance shape: destroyed Bear leaves p1/TABLE while Ogre moves p0/TABLE -> p1/TABLE during pause.
    delete game;
    startGame();
    bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    aura = put(players[1], "Test Mind Aura", ZoneNames::TABLE);
    spell = put(players[0], "Test Pop Scorch", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell, ges2), Response::RespOk) << resolveReason(ges2);
    scry = game->getPendingResolve();
    ASSERT_NE(scry, nullptr);
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::GRAVE));
    EXPECT_EQ(ogre->getDamage(), 2);

    attachMindAura(players[1], aura, players[0], ogre);
    EXPECT_EQ(ogre->getZone(), players[1]->getZones().value(ZoneNames::TABLE));

    GameCommand keepTop2;
    keepTop2.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(scry->promptId);
    ASSERT_EQ(run(players[0], keepTop2, ges2), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(spell->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    EXPECT_EQ(ogre->getDamage(), 0);
    EXPECT_EQ(bear->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(ogre->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(aura->getParentCard(), ogre);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().count(ogre), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().count(ogre), 1);
}

/// An arrow naming a permanent whose controller changes during a paused resolve must update its recorded place when
/// rebasing so reconcile does not wedge on placeStillHere.
TEST_F(ResolvePauseTest, RecoilPauseOpponentStealsArrowTargetThenUndoWorks)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *aura = put(players[1], "Test Mind Aura", ZoneNames::TABLE);
    put(players[1], "Test Leaf", ZoneNames::HAND);
    Command_CreateArrow tableArrow;
    tableArrow.set_start_player_id(players[1]->getPlayerId());
    tableArrow.set_start_zone(ZoneNames::TABLE);
    tableArrow.set_start_card_id(rock->getId());
    tableArrow.set_target_player_id(players[0]->getPlayerId());
    tableArrow.set_target_zone(ZoneNames::TABLE);
    tableArrow.set_target_card_id(ogre->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(tableArrow, rc, arrowGes), Response::RespOk);
    ASSERT_EQ(players[0]->getArrows().size(), 1);

    Server_Card *recoil = put(players[0], "Test Recoil", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], recoil, rock), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], recoil, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(rock->getZone(), players[1]->getZones().value(ZoneNames::HAND));

    GameCommand attachCmd;
    auto *attach = attachCmd.MutableExtension(Command_AttachCard::ext);
    attach->set_start_zone(ZoneNames::TABLE);
    attach->set_card_id(aura->getId());
    attach->set_target_player_id(players[0]->getPlayerId());
    attach->set_target_zone(ZoneNames::TABLE);
    attach->set_target_card_id(ogre->getId());
    GameEventStorage attachGes;
    ASSERT_EQ(run(players[1], attachCmd, attachGes), Response::RespOk);
    EXPECT_EQ(ogre->getZone(), players[1]->getZones().value(ZoneNames::TABLE));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(recoil->getZone(), players[0]->getZones().value(ZoneNames::STACK));
    EXPECT_EQ(rock->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(ogre->getZone(), players[1]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(aura->getParentCard(), ogre);
    bool foundArrow = false;
    for (const Server_Arrow *remaining : players[0]->getArrows()) {
        if (remaining->getStartCard() == rock &&
            remaining->getTargetItem() == static_cast<Server_ArrowTarget *>(ogre)) {
            foundArrow = true;
        }
    }
    EXPECT_TRUE(foundArrow);
}

} // namespace
