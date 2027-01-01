/** @file goldwardens_maelstrom_test.cpp
 *  @brief Goldwardens' Gambit (five Rebel tokens, a DB$ Attach with Choices$ per token) and Awaken the Maelstrom (the
 *         back face of Invasion of Alara: a five-step sorcery), each run from its real script through resolve with
 *         every prompt answered (#4241).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

// Full inline copies of the real Forge scripts: the fallback when FORGE_CARDSFOLDER is not set.
const char *kScripts[][2] = {
    {"gambit",
     "Name:Goldwardens' Gambit\nManaCost:6 R R\nTypes:Sorcery\nK:Affinity:Equipment\n"
     "A:SP$ Token | TokenScript$ r_2_2_rebel | TokenOwner$ You | RememberTokens$ True | TokenAmount$ 5 | SubAbility$ "
     "DBRepeat | PumpKeywords$ Haste | PumpDuration$ EOT | SpellDescription$ Create five 2/2 red Rebel creature "
     "tokens. They gain haste until end of turn. For each of those tokens, you may attach an Equipment you control "
     "to it.\n"
     "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | DefinedCards$ DirectRemembered | RepeatSubAbility$ "
     "DBAttach | SubAbility$ DBCleanup\n"
     "SVar:DBAttach:DB$ Attach | Choices$ Equipment.YouCtrl+!IsRemembered | Defined$ Imprinted | RememberAttached$ "
     "True | ChoiceTitle$ Choose an equipment to attach to this token | Optional$ True\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True | ClearRemembered$ True\n"
     "Oracle:x\n"},
    {"invasion",
     "Name:Invasion of Alara\nManaCost:W U B R G\nTypes:Battle Siege\nDefense:7\n"
     "AlternateMode:DoubleFaced\nOracle:x\n\nALTERNATE\n\n"
     "Name:Awaken the Maelstrom\nManaCost:no cost\nTypes:Sorcery\n"
     "S:Mode$ Continuous | Affected$ Card.Self | CharacteristicDefining$ True | SetColor$ All | Description$ "
     "CARDNAME is all colors.\n"
     "A:SP$ Draw | NumCards$ 2 | ValidTgts$ Player | SubAbility$ DBChangeZone | SpellDescription$ Target player "
     "draws two cards.\n"
     "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | SubAbility$ DBCopy | "
     "ChangeType$ Artifact | ChangeNum$ 1 | SpellDescription$ You may put an artifact card from your hand onto the "
     "battlefield.\n"
     "SVar:DBCopy:DB$ CopyPermanent | Choices$ Permanent.YouCtrl | ChoiceTitle$ Choose a permanent you control to "
     "copy | SubAbility$ DBCounter | SpellDescription$ Create a token that's a copy of a permanent you control.\n"
     "SVar:DBCounter:DB$ PutCounter | Choices$ Creature.YouCtrl | ChoiceTitle$ Choose one, two, or three creatures "
     "you control to distribute counters to | CounterType$ P1P1 | CounterNum$ 3 | ChoiceAmount$ 3 | "
     "MinChoiceAmount$ 1 | DividedAsYouChoose$ 3 | SubAbility$ DBDestroy | SpellDescription$ Distribute three +1/+1 "
     "counters among one, two, or three creatures you control.\n"
     "SVar:DBDestroy:DB$ Destroy | ValidTgts$ Permanent.OppCtrl | TgtPrompt$ Select target permanent an opponent "
     "controls to destroy | SpellDescription$ Destroy target permanent an opponent controls.\n"
     "Oracle:x\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"},
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

const char *kRealFiles[][2] = {
    {"gambit", "g/goldwardens_gambit.txt"},
    {"invasion", "i/invasion_of_alara_awaken_the_maelstrom.txt"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Goldwardens' Gambit", "main");
    deck.addCard("Invasion of Alara", "main");
    deck.addCard("Test Blade", "main");
    deck.addCard("Test Relic", "main");
    deck.addCard("Test Bear", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GoldwardensMaelstromTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("r_2_2_rebel",
                                      "Name:Rebel Token\nManaCost:no cost\nColors:red\nTypes:Creature Rebel\nPT:2/2\n");
        // Prefer the real Forge scripts so the test pins the actual cards; the inline copies are the fallback.
        const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
        if (!folder.isEmpty()) {
            for (const auto &[path, file] : kRealFiles) {
                QFile real(QDir(QString::fromLocal8Bit(folder)).filePath(file));
                if (real.open(QIODevice::ReadOnly | QIODevice::Text)) {
                    server.library.addScript(path, QString::fromUtf8(real.readAll()));
                }
            }
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck()});
        game->setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int count(Server_Player *p, const char *name)
    {
        return zone(p, name)->getCards().size();
    }

    /// Moves the first card called @p name from hand/library to @p to (naming @p face); returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to, const char *face = nullptr)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove m;
                    m.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    if (face) {
                        m.set_active_face(face);
                    }
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&m}, zone(player, to), 0, 0), Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static std::string refusal(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return event.GetExtension(Event_GameLogNotice::ext).reason();
            }
        }
        return {};
    }

    /// Resolves @p spell and answers every prompt: the first option of a pick, the whole amount on the first option
    /// of a division. Each prompt's kind and text is appended to @p trail; a refusal's text to @p notice.
    Response::ResponseCode resolveAll(Server_Card *spell, std::string &notice, std::string &trail)
    {
        Command_ResolveCard resolve;
        resolve.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        Response::ResponseCode code = players[0]->cmdResolveCard(resolve, rc, ges);
        notice = refusal(ges);
        for (int guard = 0; guard < 24 && code == Response::RespOk && game->getPendingResolve(); ++guard) {
            const PendingResolve *pending = game->getPendingResolve();
            trail += std::to_string(pending->spec.kind) + ":" + pending->spec.text.toStdString() + "|";
            Command_PromptResponse response;
            response.set_prompt_id(pending->promptId);
            if (pending->spec.kind == PromptSpec::PickAmounts || pending->spec.kind == PromptSpec::Divide) {
                for (int i = 0; i < pending->spec.options.size(); ++i) {
                    response.add_amount(i == 0 ? (pending->spec.kind == PromptSpec::Divide ? pending->spec.total
                                                                                            : pending->spec.max)
                                               : 0);
                }
            } else {
                response.add_option(0);
            }
            GameCommand command;
            command.MutableExtension(Command_PromptResponse::ext)->CopyFrom(response);
            ResponseContainer prc(0);
            GameEventStorage step;
            code = players[0]->processGameCommand(command, prc, step);
            notice += refusal(step);
        }
        return code;
    }

    void undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, ges), Response::RespOk);
    }

    static QList<Server_Card *> rebels(Server_Player *p)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(p, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == QLatin1String("Rebel Token")) {
                result.append(card);
            }
        }
        return result;
    }
};

TEST_F(GoldwardensMaelstromTest, GambitMakesFiveRebelsAndAttachesTheEquipmentToOne)
{
    Server_Card *blade = put(players[0], QStringLiteral("Test Blade"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Goldwardens' Gambit"), ZoneNames::STACK);
    ASSERT_NE(blade, nullptr);
    ASSERT_NE(spell, nullptr);
    std::string notice, trail;
    ASSERT_EQ(resolveAll(spell, notice, trail), Response::RespOk) << notice << " | " << trail;
    EXPECT_EQ(notice, "") << trail;
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(rebels(players[0]).size(), 5) << trail;
    int equipped = 0;
    for (const Server_Card *rebel : rebels(players[0])) {
        equipped += rebel->getAttachedCards().contains(blade) ? 1 : 0;
        EXPECT_TRUE(combatKeywordsOf(server.library, rebel, nullptr).contains("Haste", Qt::CaseInsensitive)) << trail;
        EXPECT_TRUE(rebel->getHasteReported()) << "clients are told the Rebel has haste: " << trail;
    }
    EXPECT_EQ(equipped, 1) << trail;
    EXPECT_NE(blade->getParentCard(), nullptr) << trail;
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 0);
}

TEST_F(GoldwardensMaelstromTest, GambitUndoRemovesTheTokensAndFreesTheEquipment)
{
    Server_Card *blade = put(players[0], QStringLiteral("Test Blade"), ZoneNames::TABLE);
    Server_Card *spell = put(players[0], QStringLiteral("Goldwardens' Gambit"), ZoneNames::STACK);
    ASSERT_NE(blade, nullptr);
    ASSERT_NE(spell, nullptr);
    std::string notice, trail;
    ASSERT_EQ(resolveAll(spell, notice, trail), Response::RespOk) << notice << " | " << trail;
    ASSERT_EQ(rebels(players[0]).size(), 5) << trail;
    undo();
    EXPECT_EQ(rebels(players[0]).size(), 0);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 1);
}

TEST_F(GoldwardensMaelstromTest, AwakenTheMaelstromResolvesEveryStep)
{
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *victim = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *relic = put(players[0], QStringLiteral("Test Relic"), ZoneNames::HAND);
    put(players[0], QStringLiteral("Invasion of Alara"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Invasion of Alara"), ZoneNames::STACK, "Awaken the Maelstrom");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(victim, nullptr);
    ASSERT_NE(relic, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, players[0]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, victim), Response::RespOk);
    const int hand = count(players[0], ZoneNames::HAND);
    std::string notice, trail;
    ASSERT_EQ(resolveAll(spell, notice, trail), Response::RespOk) << notice << " | " << trail;
    EXPECT_EQ(notice, "") << trail;
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1) << "two cards drawn, one artifact put onto the table: " << trail;
    EXPECT_EQ(relic->getZone()->getName(), QString(ZoneNames::TABLE)) << "the artifact was put onto the battlefield: " << trail;
    int copies = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        const bool original = card == bear || card == relic;
        const QString name = card->getName();
        copies += (!original && (name == QLatin1String("Test Bear") || name == QLatin1String("Test Relic"))) ? 1 : 0;
    }
    EXPECT_EQ(copies, 1) << "exactly one token copy of the chosen permanent: " << trail;
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0) << "the opponent's permanent is destroyed: " << trail;
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("+1/+1")), 3) << trail;
}

} // namespace
