/** @file changezone_attacking_return_test.cpp
 *  @brief param:ChangeZone.Attacking: `Attacking$ True` on a targeted or `Defined$ Self` return from a graveyard to the
 *         battlefield (rule 508.4). Like a pick: the only opponent is attacked, or the player is asked; outside combat
 *         the move stays manual.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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

// Yore-Tiller Nephilim's return, as a spell.
const char *kReturn = "Name:Test Return\nManaCost:2 B\nTypes:Sorcery\n"
                      "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                      "Tapped$ True | Attacking$ True\n";
const char *kReturnUntapped = "Name:Test Untapped Return\nManaCost:2 B\nTypes:Sorcery\n"
                              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                              "Attacking$ True\n";
// Olivia, Crimson Bride: remembering the returned card rides along with the attack (Q6b).
const char *kReturnRemember = "Name:Test Remember Return\nManaCost:2 B\nTypes:Sorcery\n"
                              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                              "Tapped$ True | Attacking$ True | RememberChanged$ True\n";
// T8-136: GainControl$ returns the card under the caster's control; the caster is the attacking player.
const char *kReturnGain = "Name:Test Gain Return\nManaCost:2 B\nTypes:Sorcery\n"
                          "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                          "Tapped$ True | Attacking$ True | GainControl$ True\n";
// T8-136: a damage trigger returns a creature card attacking the player the damage went to.
const char *kRetaliator = "Name:Test Retaliator\nManaCost:1 R\nTypes:Enchantment\n"
                          "T:Mode$ DamageDone | ValidSource$ Card | ValidTarget$ Player | Execute$ TrigReturn | "
                          "TriggerZones$ Battlefield\n"
                          "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
                          "ValidTgts$ Creature | Tapped$ True | Attacking$ TriggeredTarget\n";
const char *kBolt = "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n";
// Jocasta, Automaton Avenger: the card returns itself when its controller attacks.
const char *kPhoenix = "Name:Test Phoenix\nManaCost:3 R\nTypes:Creature Phoenix\nPT:2/2\n"
                       "T:Mode$ AttackersDeclared | ValidAttackers$ Creature | AttackingPlayer$ You | "
                       "TriggerZones$ Graveyard | Execute$ TrigReturn\n"
                       "SVar:TrigReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ "
                       "Battlefield | Tapped$ True | Attacking$ True\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Return", "Test Untapped Return", "Test Remember Return", "Test Gain Return",
                             "Test Retaliator", "Test Bolt", "Test Phoenix", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneAttackingReturnTest : public ::testing::Test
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
        server.library.addScript("return", kReturn);
        server.library.addScript("untappedreturn", kReturnUntapped);
        server.library.addScript("rememberreturn", kReturnRemember);
        server.library.addScript("gainreturn", kReturnGain);
        server.library.addScript("retaliator", kRetaliator);
        server.library.addScript("bolt", kBolt);
        server.library.addScript("phoenix", kPhoenix);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    /// Starts a game with @p playerCount players (2 or 3).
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

    static Response::ResponseCode resolveWith(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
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

    /// Makes combat active: @p bear (already on the battlefield) declared against @p defenderId, attackers confirmed.
    void makeCombatActive(Server_Player *attacker, Server_Card *bear, int defenderId)
    {
        ASSERT_NE(bear, nullptr);
        game->setActivePhase(5); // DECLARE_ATTACKERS
        Command_DeclareAttacker decl;
        decl.set_card_id(bear->getId());
        decl.set_defender_player_id(defenderId);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attacker->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        ASSERT_EQ(combatStep(attacker, Command_ConfirmCombat::ATTACKERS), Response::RespOk);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    /// Puts @p spellName on @p caster's stack aimed at @p victim and resolves it.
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

    /// Points @p source (on the stack) at @p target, a card or a player.
    static Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(source->getId());
        if (auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return from->cmdCreateArrow(cmd, rc, ges);
    }

    /// The attack @p card makes, or null when it is not attacking.
    const CombatAttack *attackOf(Server_Player *controller, Server_Card *card)
    {
        return game->getCombat().findAttack(controller->getPlayerId(), card->getId());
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
};

TEST_F(ChangeZoneAttackingReturnTest, TargetedReturnEntersTappedAndAttacking)
{
    startGame(2);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Return", victim, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u) << "one opponent: nothing to ask";
    ASSERT_TRUE(onTable(players[0], victim));
    EXPECT_TRUE(victim->getTapped());
    EXPECT_TRUE(victim->getAttacking());
    const CombatAttack *attack = attackOf(players[0], victim);
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
    EXPECT_TRUE(attack->enteredAttacking);
}

TEST_F(ChangeZoneAttackingReturnTest, WithoutTappedTheCardAttacksUntapped)
{
    startGame(2);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Untapped Return", victim, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], victim));
    EXPECT_FALSE(victim->getTapped());
    EXPECT_NE(attackOf(players[0], victim), nullptr);
}

TEST_F(ChangeZoneAttackingReturnTest, TargetedReturnAsksWhichOpponentWithMoreThanOne)
{
    startGame(3);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Return", victim, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().kind(), ServerInfo_Prompt::PICK_PLAYER);
    ASSERT_EQ(req.prompt().options_size(), 2);
    EXPECT_FALSE(onTable(players[0], victim)) << "nothing moves before the answer";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), 1, done), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], victim));
    const CombatAttack *attack = attackOf(players[0], victim);
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[2]->getPlayerId()) << "the second option offered";
}

TEST_F(ChangeZoneAttackingReturnTest, SelfReturnEntersTappedAndAttacking)
{
    startGame(2);
    Server_Card *phoenix = put(players[0], "Test Phoenix", ZoneNames::GRAVE);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], offer, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], phoenix));
    EXPECT_TRUE(phoenix->getTapped());
    EXPECT_TRUE(phoenix->getAttacking());
    const CombatAttack *attack = attackOf(players[0], phoenix);
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
}

TEST_F(ChangeZoneAttackingReturnTest, SelfReturnAsksWhichOpponentWithMoreThanOne)
{
    startGame(3);
    Server_Card *phoenix = put(players[0], "Test Phoenix", ZoneNames::GRAVE);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], offer, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().kind(), ServerInfo_Prompt::PICK_PLAYER);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), 1, done), Response::RespOk);
    const CombatAttack *attack = attackOf(players[0], phoenix);
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[2]->getPlayerId());
}

TEST_F(ChangeZoneAttackingReturnTest, OutsideCombatStaysManual)
{
    startGame(2);
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    EXPECT_EQ(castAt(players[0], "Test Return", victim, ges), Response::RespContextError);
    EXPECT_EQ(victim->getZone(), zone(players[0], ZoneNames::GRAVE)) << "a refusal moves nothing";
}

TEST_F(ChangeZoneAttackingReturnTest, ACardOfANonAttackingPlayerEntersWithoutAttacking)
{
    startGame(3);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    // No GainControl$: the card enters under its owner's control, and that player isn't attacking (CR 506.3b).
    Server_Card *victim = put(players[1], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Return", victim, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u);
    ASSERT_TRUE(onTable(players[1], victim));
    EXPECT_TRUE(victim->getTapped());
    EXPECT_FALSE(victim->getAttacking());
    EXPECT_EQ(attackOf(players[1], victim), nullptr);
}

TEST_F(ChangeZoneAttackingReturnTest, RememberingTheReturnedCardRidesAlongWithTheAttack)
{
    startGame(2);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Remember Return", victim, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], victim));
    EXPECT_TRUE(victim->getTapped());
    EXPECT_TRUE(victim->getAttacking());
}

// T8-136: the card comes from the defending player's graveyard and enters under the caster's control, so the caster
// (not the card's owner) is the attacking player.
TEST_F(ChangeZoneAttackingReturnTest, GainControlReturnAttacksForTheTaker)
{
    startGame(2);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    Server_Card *victim = put(players[1], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[0], "Test Gain Return", victim, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], victim)) << "GainControl$: the caster gets the card";
    EXPECT_TRUE(victim->getTapped());
    EXPECT_TRUE(victim->getAttacking());
    const CombatAttack *attack = attackOf(players[0], victim);
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
}

// T8-136: `Attacking$ TriggeredTarget` attacks the player the trigger's target was, read from the offered event.
TEST_F(ChangeZoneAttackingReturnTest, TriggeredTargetAttacksTheDamagedPlayer)
{
    startGame(2);
    makeCombatActive(players[0], put(players[0], "Test Bear", ZoneNames::TABLE), players[1]->getPlayerId());
    put(players[0], "Test Retaliator", ZoneNames::TABLE);
    Server_Card *victim = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage boltGes;
    ASSERT_EQ(resolveWith(players[0], bolt, boltGes), Response::RespOk);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr) << "the damage trigger is offered";
    ASSERT_EQ(arrowTo(players[0], offer, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveWith(players[0], offer, ges), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], victim));
    EXPECT_TRUE(victim->getTapped());
    EXPECT_TRUE(victim->getAttacking());
    const CombatAttack *attack = attackOf(players[0], victim);
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
}

TEST(ChangeZoneAttackingReturnSupport, OnlyThePlainReturnIsSupported)
{
    const auto manual = [](const QString &rest) {
        return rules::checkAbilityLink(
                   rules::ScriptAbility::parse(
                       QStringLiteral("DB$ ChangeZone | Destination$ Battlefield | Tapped$ True | ") + rest))
            .contains(QStringLiteral("param:ChangeZone.Attacking"));
    };
    const QString targeted = QStringLiteral("Origin$ Graveyard | ValidTgts$ Creature.YouCtrl | ");
    const QString self = QStringLiteral("Origin$ Graveyard | Defined$ Self | ");
    for (const QString &shape : {targeted, self}) {
        EXPECT_FALSE(manual(shape + "Attacking$ True"));
        // Q6b: remembering the card and counters put on as it enters ride along.
        EXPECT_FALSE(manual(shape + "Attacking$ True | RememberChanged$ True")) << shape.toStdString();
        EXPECT_FALSE(manual(shape + "Attacking$ True | WithCountersType$ FINALITY")) << shape.toStdString();
        // T8-136: GainControl$ rides along (the taker is the attacking player).
        EXPECT_FALSE(manual(shape + "Attacking$ True | GainControl$ True")) << shape.toStdString();
        EXPECT_TRUE(manual(shape + "Attacking$ TriggeredDefender")) << shape.toStdString();
        EXPECT_TRUE(manual(shape + "Attacking$ True | FaceDown$ True")) << shape.toStdString();
    }
    // T8-136: a combat-damage trigger names the player it attacks, for a targeted move.
    EXPECT_FALSE(manual(targeted + "Attacking$ TriggeredTarget"));
    EXPECT_TRUE(manual(self + "Attacking$ TriggeredTarget"));
    // ... and only a graveyard return: the resolver joins the combat from there.
    EXPECT_TRUE(manual("Origin$ Exile | ValidTgts$ Creature.YouCtrl | Attacking$ TriggeredTarget"));
    EXPECT_FALSE(manual("Origin$ Graveyard | Attacking$ True")) << "the implicit self return (Interceptor)";
    // Q6b: the card itself returning from exile attacks (Senu, Keen-Eyed Protector).
    EXPECT_FALSE(manual("Origin$ Exile | Defined$ Self | Attacking$ True"));
    EXPECT_TRUE(manual("Origin$ Graveyard | Defined$ TriggeredNewCardLKICopy | Attacking$ True"));
}

} // namespace
