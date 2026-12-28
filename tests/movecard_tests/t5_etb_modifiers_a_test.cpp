/** @file t5_etb_modifiers_a_test.cpp
 *  @brief ChangeZone "enters with" modifiers: `GainControl$`, `AttachedTo$`, `WithCountersType$` /
 *         `WithCountersAmount$`, `ExileFaceDown$`, `Tapped$` / `Attacking$` and `FaceDown$` (with
 *         `FaceDownPower$` / `FaceDownToughness$` / `FaceDownSetType$`). The support checks read the shapes, and the
 *         server carries each one out on the moved card. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"aura", "Name:Test Aura\nManaCost:R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    // AttachedTo$ Self on the caster's own hand pick.
    {"binder", "Name:Test Binder\nManaCost:2\nTypes:Artifact Creature Golem\nPT:2/2\n"
               "A:AB$ ChangeZone | Cost$ 0 | Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | "
               "AttachedTo$ Self | Mandatory$ True\n"},
    // AttachedTo$ TriggeredSourceLKICopy: the Aura goes onto the creature that dealt the damage.
    {"attacher", "Name:Test Attacher\nManaCost:2\nTypes:Artifact Creature Golem\nPT:1/4\n"
                 "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
                 "TriggerZones$ Battlefield | Execute$ TrigAttach\n"
                 "SVar:TrigAttach:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | "
                 "AttachedTo$ TriggeredSourceLKICopy | Mandatory$ True\n"},
    // Counters, a control change and tapped on an untargeted graveyard pick.
    {"counters", "Name:Test Return Counters\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature | "
                 "Hidden$ True | WithCountersType$ P1P1 | WithCountersAmount$ 2 | GainControl$ True | "
                 "Tapped$ True | Mandatory$ True\n"},
    // Face down into exile from the hand.
    {"exiledown", "Name:Test Hand Exile Down\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                  "ExileFaceDown$ True | Mandatory$ True\n"},
    // Face down onto the battlefield with a custom P/T and extra types.
    {"facedown", "Name:Test Face Down\nManaCost:1 U\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                 "FaceDown$ True | FaceDownPower$ 5 | FaceDownToughness$ 5 | "
                 "FaceDownSetType$ Artifact & Creature\n"},
    // Tapped and attacking on a targeted graveyard return.
    {"attackreturn", "Name:Test Attack Return\nManaCost:1 R\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn | "
                     "Tapped$ True | Attacking$ True\n"},
    // Attacking$ TriggeredDefender: the creature enters attacking the player the attack trigger defended.
    {"kaalia", "Name:Test Kaalia\nManaCost:2 R W\nTypes:Creature Angel\nPT:3/3\n"
               "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigPut\n"
               "SVar:TrigPut:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
               "Tapped$ True | Attacking$ TriggeredDefender | Mandatory$ True\n"},
    // No Origin$: the card the trigger left returns from wherever it went, under the trigger controller's control
    // (Kaya's Ghostform, Necrogen Communion).
    {"communion", "Name:Test Communion\nManaCost:1 B\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                  "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.AttachedBy | "
                  "Execute$ TrigReturn\n"
                  "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Battlefield | "
                  "GainControl$ True\n"},
    // The dies trigger Presumed Dead grants, printed on the creature: the second link names the card the first returns.
    {"presumed", "Name:Test Presumed\nManaCost:1 B\nTypes:Creature Rogue\nPT:2/2\n"
                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ "
                 "TrigReturn | TriggerController$ TriggeredCardController\n"
                 "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ "
                 "TriggeredNewCardLKICopy | SubAbility$ DBSuspect\n"
                 "SVar:DBSuspect:DB$ AlterAttribute | Attributes$ Suspected | Defined$ TriggeredNewCardLKICopy\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Aura", "Test Binder", "Test Attacher",
                             "Test Return Counters", "Test Hand Exile Down", "Test Face Down", "Test Attack Return",
                             "Test Kaalia", "Test Communion", "Test Presumed"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EtbModifiersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(int playerCount)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
        ResponseContainer rc(0);
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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

    /// Moves the first card called @p name from hand or the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = zone(player, from);
            Server_CardZone *dest = zone(player, to);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = dest->getCards();
                    CardToMove move;
                    // the library addresses cards by position, the hand by id
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, source, {&move}, dest, 0, 0), Response::RespOk);
                    for (Server_Card *moved : dest->getCards()) {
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

    /// Sends everything in the player's hand to exile, so a test controls what the hand holds.
    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, zone(player, ZoneNames::EXILE), 0, 0), Response::RespOk);
        }
    }

    static Response::ResponseCode resolveWith(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode combatStep(Server_Player *p, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return p->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Makes combat active: @p attackerCard (already on the battlefield) declared against @p defenderId.
    void makeCombatActive(Server_Player *attacker, Server_Card *attackerCard, int defenderId)
    {
        ASSERT_NE(attackerCard, nullptr);
        game->setActivePhase(5); // DECLARE_ATTACKERS
        Command_DeclareAttacker decl;
        decl.set_card_id(attackerCard->getId());
        decl.set_defender_player_id(defenderId);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attacker->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        ASSERT_EQ(combatStep(attacker, Command_ConfirmCombat::ATTACKERS), Response::RespOk);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    /// Puts @p spellName on the caster's stack aimed at @p victim and resolves it.
    Response::ResponseCode
    castAt(Server_Player *caster, const QString &spellName, Server_Card *victim, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        if (!spell || !victim) {
            return Response::RespInternalError;
        }
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(victim->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(victim->getZone()->getName().toStdString());
        cmd.set_target_card_id(victim->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
        return resolveWith(caster, spell, ges);
    }

    /// The offered trigger waiting on the stack, or null.
    static Server_Card *offerOf(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static bool onTable(Server_Player *player, Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(card);
    }

    static int countersOf(const Server_Card *card, const char *forge)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(forge)));
    }
};

const QString kAttacking = QStringLiteral("param:ChangeZone.Attacking");
const QString kAttachedTo = QStringLiteral("param:ChangeZone.AttachedTo");
const QString kCounters = QStringLiteral("param:ChangeZone.WithCounters");
const QString kExileFaceDown = QStringLiteral("param:ChangeZone.ExileFaceDown");
const QString kFaceDown = QStringLiteral("param:ChangeZone.FaceDown");
const QString kGainControl = QStringLiteral("param:ChangeZone.GainControl");
const QString kTapped = QStringLiteral("param:ChangeZone.Tapped");

QStringList reasonsFor(const char *line, bool defendingPlayer = false)
{
    rules::TriggerScope scope;
    scope.hasTriggeredDefendingPlayer = defendingPlayer;
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr, scope);
}

} // namespace

// --- the support checks -------------------------------------------------------------------------------------------

TEST(EtbModifiersSupport, GainControlIsReadOnTheShapesThatTakeControl)
{
    // A targeted graveyard return and a hand pick the server moves under the caster.
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                            "GainControl$ True")
                     .contains(kGainControl));
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                            "GainControl$ True")
                     .contains(kGainControl));
    // #2778: so does a targeted exiled card, but only for the caster.
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Creature | "
                            "GainControl$ True")
                     .contains(kGainControl));
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Creature | "
                           "GainControl$ ChosenPlayer")
                    .contains(kGainControl));
}

TEST(EtbModifiersSupport, AttachedToIsReadOnTheHostsTheServerFinds)
{
    // Defined$ Self return from a graveyard, onto the trigger's card.
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                            "AttachedTo$ TriggeredCardLKICopy")
                     .contains(kAttachedTo));
    // A targeted return attached to the source.
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Aura | "
                            "AttachedTo$ Self")
                     .contains(kAttachedTo));
    // A hand pick attached to the source, or to the damage source of the trigger (Holy Avenger).
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | "
                            "AttachedTo$ Self")
                     .contains(kAttachedTo));
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | "
                            "AttachedTo$ TriggeredSourceLKICopy")
                     .contains(kAttachedTo));
    // A host the server cannot find stays manual.
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Aura | "
                           "AttachedTo$ Creature.YouCtrl")
                    .contains(kAttachedTo));
}

TEST(EtbModifiersSupport, CountersAreReadOnTheMovesThatPutThem)
{
    // Untargeted graveyard pick.
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Hidden$ True | "
                            "ChangeType$ Creature | WithCountersType$ P1P1 | WithCountersAmount$ 2")
                     .contains(kCounters));
    // Hand pick.
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | Hidden$ True | "
                            "ChangeType$ Creature | WithCountersType$ P1P1")
                     .contains(kCounters));
    // Exiling a graveyard card with counters.
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card | "
                            "WithCountersType$ FINALITY | WithCountersAmount$ 1")
                     .contains(kCounters));
    // A keyword counter the server doesn't run stays manual.
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Hidden$ True | "
                           "ChangeType$ Creature | WithCountersType$ decayed")
                    .contains(kCounters));
    // Counters onto a card that does not enter the battlefield or exile.
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Permanent | "
                           "WithCountersType$ P1P1")
                    .contains(kCounters));
}

TEST(EtbModifiersSupport, ExileFaceDownIsReadOnlyIntoExile)
{
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                            "ExileFaceDown$ True")
                     .contains(kExileFaceDown));
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                           "ExileFaceDown$ True")
                    .contains(kExileFaceDown));
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                           "ExileFaceDown$ False")
                    .contains(kExileFaceDown));
}

TEST(EtbModifiersSupport, TappedIsReadOnlyOntoTheBattlefield)
{
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                            "Tapped$ True")
                     .contains(kTapped));
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature | "
                           "Tapped$ True")
                    .contains(kTapped));
}

TEST(EtbModifiersSupport, FaceDownIsReadForTheGraveyardReturnAndTheHandPick)
{
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                            "FaceDown$ True | FaceDownPower$ 2 | FaceDownToughness$ 2 | "
                            "FaceDownSetType$ Artifact & Creature")
                     .contains(kFaceDown));
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                            "FaceDown$ True")
                     .contains(kFaceDown));
    // A power without a toughness is not read.
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                           "FaceDown$ True | FaceDownPower$ 5")
                    .contains(kFaceDown));
    // The set type must include Creature.
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                           "FaceDown$ True | FaceDownSetType$ Artifact")
                    .contains(QStringLiteral("param:ChangeZone.FaceDownSetType")));
}

TEST(EtbModifiersSupport, TriggeredDefenderIsReadOnlyOnTheHandPick)
{
    const char *hand = "DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                       "Tapped$ True | Attacking$ TriggeredDefender";
    // The trigger's event has to supply the defending player.
    EXPECT_TRUE(reasonsFor(hand).contains(kAttacking));
    EXPECT_FALSE(reasonsFor(hand, true).contains(kAttacking));
    // A graveyard return names its defender another way: still manual.
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                           "Attacking$ TriggeredDefender",
                           true)
                    .contains(kAttacking));
    // The other attacking forms stay unread.
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                           "Attacking$ TriggeredTarget",
                           true)
                    .contains(kAttacking));
}

TEST(EtbModifiersSupport, NoOriginIsReadForTheTriggeredNewReturn)
{
    // The card the trigger left returns from wherever it went (Kaya's Ghostform, Necrogen Communion).
    EXPECT_FALSE(reasonsFor("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Battlefield | "
                            "GainControl$ True")
                     .contains(kGainControl));
    // Another defined form still needs an origin the server can read.
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Defined$ TriggeredCardLKICopy | Destination$ Battlefield | "
                           "GainControl$ True")
                    .contains(kGainControl));
    // Another destination is not a return.
    EXPECT_TRUE(reasonsFor("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Destination$ Hand | "
                           "GainControl$ True")
                    .contains(kGainControl));
}

// --- the server moves ---------------------------------------------------------------------------------------------

TEST_F(EtbModifiersTest, GraveyardPickEntersWithCountersUnderTheCastersControlTapped)
{
    startGame(2);
    Server_Card *victim = put(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(victim, nullptr);
    Server_Card *spell = put(players[0], "Test Return Counters", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], victim)) << "the caster takes control of it";
    EXPECT_TRUE(victim->getTapped());
    EXPECT_EQ(countersOf(victim, "P1P1"), 2);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().contains(victim));
    EXPECT_FALSE(victim->getTapped());
    EXPECT_EQ(countersOf(victim, "P1P1"), 0);
}

TEST_F(EtbModifiersTest, HandPickEntersAttachedToTheSource)
{
    startGame(2);
    Server_Card *binder = put(players[0], "Test Binder", ZoneNames::TABLE);
    ASSERT_NE(binder, nullptr);
    emptyHand(players[0]);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::HAND);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(activate(players[0], binder), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], ability, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], aura));
    EXPECT_EQ(aura->getParentCard(), binder);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(aura));
    EXPECT_TRUE(binder->getAttachedCards().isEmpty());
}

TEST_F(EtbModifiersTest, HandPickEntersAttachedToTheDamageSource)
{
    startGame(3);
    game->setActivePhase(5); // DECLARE_ATTACKERS
    Server_Card *attacher = put(players[0], "Test Attacher", ZoneNames::TABLE);
    ASSERT_NE(attacher, nullptr);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setPT(QStringLiteral("2/2"));
    emptyHand(players[0]);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::HAND);
    ASSERT_NE(aura, nullptr);

    Command_DeclareAttacker decl;
    decl.set_card_id(bear->getId());
    decl.set_defender_player_id(players[1]->getPlayerId());
    decl.set_defender_card_id(-1);
    decl.set_force(true);
    ResponseContainer rc(0);
    GameEventStorage declared;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(decl, rc, declared), Response::RespOk);
    ASSERT_EQ(combatStep(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(6); // DECLARE_BLOCKERS
    ASSERT_EQ(combatStep(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    Command_DealCombatDamage damage;
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(damage, rc, dealt), Response::RespOk);

    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], offer, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], aura));
    EXPECT_EQ(aura->getParentCard(), bear) << "the creature that dealt the damage, not the watcher";
}

TEST_F(EtbModifiersTest, HandCardIsExiledFaceDown)
{
    startGame(2);
    emptyHand(players[0]);
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(victim, nullptr);
    Server_Card *spell = put(players[0], "Test Hand Exile Down", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], spell, ges), Response::RespOk);
    ASSERT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().contains(victim));
    EXPECT_TRUE(victim->getFaceDown());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(victim));
    EXPECT_FALSE(victim->getFaceDown());
}

TEST_F(EtbModifiersTest, TargetedGraveyardReturnEntersFaceDownWithACustomPTAndTypes)
{
    startGame(2);
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(victim, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Face Down", victim, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], victim));
    EXPECT_TRUE(victim->getFaceDown());
    EXPECT_EQ(victim->getPT(), QStringLiteral("5/5"));
    QStringList types{QStringLiteral("Creature")};
    EXPECT_TRUE(game->eotApplyTypes(players[0]->getPlayerId(), victim->getId(), types));
    EXPECT_TRUE(types.contains(QStringLiteral("Artifact")));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(victim));
    EXPECT_FALSE(victim->getFaceDown());
}

TEST_F(EtbModifiersTest, TargetedGraveyardReturnEntersTappedAndAttacking)
{
    startGame(2);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(victim, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Attack Return", victim, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], victim));
    EXPECT_TRUE(victim->getTapped());
    EXPECT_TRUE(victim->getAttacking());
    const CombatAttack *attack = game->getCombat().findAttack(players[0]->getPlayerId(), victim->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(victim));
    EXPECT_FALSE(victim->getAttacking());
}

TEST_F(EtbModifiersTest, TriggeredDefenderEntersAttackingTheDefendedPlayer)
{
    startGame(3);
    Server_Card *kaalia = put(players[0], "Test Kaalia", ZoneNames::TABLE);
    ASSERT_NE(kaalia, nullptr);
    emptyHand(players[0]);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    makeCombatActive(players[0], kaalia, players[1]->getPlayerId());

    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], offer, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], bear));
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(bear->getAttacking());
    const CombatAttack *attack = game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId()) << "the player the trigger defended";
}

TEST_F(EtbModifiersTest, ReturnWithNoOriginComesBackUnderTheCastersControl)
{
    startGame(2);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *aura = put(players[0], "Test Communion", ZoneNames::TABLE);
    ASSERT_NE(aura, nullptr);
    aura->setParentCard(bear);

    // The enchanted creature dies.
    CommandContainer container;
    container.set_game_id(1);
    Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[1]->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
    cmd->set_target_player_id(players[1]->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    ResponseContainer rc(0);
    GameEventStorage moved;
    ASSERT_EQ(players[1]->processGameCommand(container.game_command(0), rc, moved), Response::RespOk);
    moved.sendToGame(game);

    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], offer, ges), Response::RespOk);
    EXPECT_TRUE(onTable(players[0], bear)) << "returned under the trigger controller's control";
    EXPECT_FALSE(zone(players[1], ZoneNames::GRAVE)->getCards().contains(bear));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().contains(bear));
    EXPECT_FALSE(onTable(players[0], bear));
}

/// #2555: "return it to the battlefield under its owner's control and suspect it" (Presumed Dead).
TEST_F(EtbModifiersTest, AReturnedCardIsSuspectedByTheNextLinkAndUndoes)
{
    startGame(2);
    Server_Card *rogue = put(players[0], "Test Presumed", ZoneNames::TABLE);
    ASSERT_NE(rogue, nullptr);
    CommandContainer container;
    container.set_game_id(1);
    Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(rogue->getId());
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    ResponseContainer rc(0);
    GameEventStorage moved;
    ASSERT_EQ(players[0]->processGameCommand(container.game_command(0), rc, moved), Response::RespOk);
    moved.sendToGame(game);

    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], offer, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], rogue));
    EXPECT_TRUE(rogue->isSuspected());

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(rogue));
    EXPECT_FALSE(onTable(players[0], rogue));
    EXPECT_FALSE(rogue->isSuspected());
}
