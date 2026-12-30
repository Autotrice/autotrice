/** @file effect_static_remember_combat_test.cpp
 *  @brief An Effect that remembers an offered trigger's event player (`RememberObjects$ TriggeredPlayer`, FX-S4-PLAYER)
 *         and a combat static that reads it back as `ControlledBy Remembered`; F3-10: an effect's `SpellCast` and
 *         `LandPlayed` triggers that name `ValidCard$ ...IsRemembered`; `DamageDone` triggers on a remembered source
 *         or target; `Phase` triggers on a remembered player; F3-8: delayed triggers that remember the card that set
 *         the outer trigger off (`TriggeredCardLKICopy`) or the source's imprinted cards (`ImprintedLKI`).
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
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

// Test Watcher: on entering, remembers its own controller (the triggering event's player) and stops that
// player's creatures from attacking until end of turn.
const char *kScripts[][2] = {
    {"watcher", "Name:Test Watcher\nManaCost:1\nTypes:Creature Human\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                "TrigRemember | TriggerDescription$ When this enters, its controller's other creatures can't "
                "attack this turn.\n"
                "SVar:TrigRemember:DB$ Effect | RememberObjects$ TriggeredPlayer | StaticAbilities$ STCantAttack\n"
                "SVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature.ControlledBy Remembered\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"test land", "Name:Test Land\nTypes:Land\n"},
    // F3-10: the effect's source; its trigger lines are read by the effect entries the tests add by hand.
    {"test source", "Name:Test Source\nManaCost:1\nTypes:Artifact\n"
                    "SVar:Cast:Mode$ SpellCast | ValidCard$ Card.IsRemembered | ValidActivatingPlayer$ You | Execute$ "
                    "Heal\n"
                    "SVar:Play:Mode$ LandPlayed | ValidCard$ Land.IsRemembered | Execute$ Heal\n"
                    "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"
                    "SVar:Hit:Mode$ DamageDone | ValidSource$ Creature.IsRemembered | ValidTarget$ Player | "
                    "CombatDamage$ True | Execute$ Heal\n"
                    "SVar:Hurt:Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Creature.IsRemembered | "
                    "CombatDamage$ True | Execute$ Heal\n"
                    "SVar:Untap:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.IsRemembered | Execute$ Heal\n"},
    // F3-10: an effect that remembers the targeted player and watches that player's upkeep.
    {"test hex",
     "Name:Test Hex\nManaCost:1 U\nTypes:Sorcery\n"
     "A:SP$ Effect | ValidTgts$ Player | RememberObjects$ Targeted | Triggers$ Untap | Duration$ Permanent\n"
     "SVar:Untap:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.IsRemembered | Execute$ Heal\n"
     "SVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // F3-8: a delayed trigger that remembers the card its own enters trigger was about, then bounces it.
    {"echo", "Name:Test Echo\nManaCost:1 U\nTypes:Creature Spirit\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ DelTrig | "
             "TriggerDescription$ When this enters, return it to its owner's hand at the beginning of the next end "
             "step.\n"
             "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | RememberObjects$ "
             "TriggeredCardLKICopy | Execute$ Bounce\n"
             "SVar:Bounce:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Battlefield | Destination$ "
             "Hand\n"},
    // F3-8: the same form from a dies trigger: the remembered card is now in the graveyard.
    {"phoenix", "Name:Test Phoenix\nManaCost:1 R\nTypes:Creature Phoenix\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ "
                "DelTrig | TriggerDescription$ When this dies, return it to its owner's hand at the beginning of the "
                "next end step.\n"
                "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | RememberObjects$ "
                "TriggeredCardLKICopy | Execute$ Return\n"
                "SVar:Return:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | Destination$ "
                "Hand\n"},
    // F3-8: imprint the exiled card on the source, then return it at end of turn from a delayed trigger.
    {"snare", "Name:Test Snare\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
              "TrigExile | TriggerDescription$ When this enters, exile another target creature until end of turn.\n"
              "SVar:TrigExile:DB$ ChangeZone | ValidTgts$ Creature.Other | Origin$ Battlefield | Destination$ Exile | "
              "Imprint$ True | SubAbility$ DelTrig\n"
              "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | RememberObjects$ ImprintedLKI | "
              "Execute$ Return\n"
              "SVar:Return:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Exile | Destination$ "
              "Battlefield\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Watcher", "Test Bear", "Test Bear", "Test Land", "Test Land", "Test Source",
                             "Test Hex", "Test Echo", "Test Phoenix", "Test Snare"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectStaticRememberPlayerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Enters a card from hand onto the battlefield by a move command, as a client would (so its own enters-the-
    /// battlefield trigger is offered the normal way); returns it.
    static Server_Card *enter(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    /// The offered-trigger tokens on @p player's stack.
    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Declares @p attacker at player 1, optionally blocks it with @p blocker, and deals combat damage.
    void attackAndDeal(Server_Card *attacker, Server_Card *blocker)
    {
        ResponseContainer rc(0);
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(1);
        declare.set_defender_card_id(-1);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges2;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges2), Response::RespOk);
        game->setActivePhase(6);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attacker->getId());
            GameEventStorage ges3;
            ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges3), Response::RespOk);
        }
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage ges4;
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, ges4), Response::RespOk);
        Command_DealCombatDamage deal;
        GameEventStorage ges5;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, ges5), Response::RespOk);
        ges5.sendToGame(game);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Points an arrow from the spell @p spell on the stack at @p target.
    static Response::ResponseCode arrowToCard(Server_Player *player, Server_Card *spell, Server_Card *target)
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

    /// Moves @p card from its zone to @p zone, then makes the offers the move set off.
    static void moveAndOffer(Server_Game *game, Server_Card *card, const char *zone)
    {
        Server_CardZone *from = card->getZone();
        auto *owner = qobject_cast<Server_Player *>(from->getPlayer());
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(owner->moveCard(ges, from, {&move}, owner->getZones().value(zone), 0, 0), Response::RespOk);
        game->offerTriggers(ges);
    }
};

} // namespace

TEST_F(EffectStaticRememberPlayerTest, RemembersTheEnteringCreaturesControllerAsTheTriggeredPlayer)
{
    startGame();
    Server_Card *inHand = put(players[0], "Test Watcher", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    Server_Card *watcher = enter(players[0], inHand);
    ASSERT_NE(watcher, nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);

    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);

    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = mine->getId();
    attack.defenderPlayerId = 1;
    EXPECT_FALSE(combatRestrictionIssues(game, server.library, {attack}, false).isEmpty())
        << "the remembered player's own creature can't attack";

    attack.attackerPlayerId = 1;
    attack.attackerCardId = theirs->getId();
    attack.defenderPlayerId = 0;
    EXPECT_TRUE(combatRestrictionIssues(game, server.library, {attack}, false).isEmpty())
        << "the other player's creature is unaffected";
}

TEST_F(EffectStaticRememberPlayerTest, UndoDropsTheRememberedPlayerRestriction)
{
    startGame();
    Server_Card *inHand = put(players[0], "Test Watcher", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    Server_Card *watcher = enter(players[0], inHand);
    ASSERT_NE(watcher, nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().remembersPlayer);

    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

namespace
{
/// Adds an effect entry that remembers @p remembered and carries the source's trigger lines @p triggers.
int addTriggerEffect(Server_Game *game, const Server_Card *source, const QStringList &triggers, Server_Card *remembered)
{
    EffectStatic entry;
    entry.controllerId = 0;
    entry.sourcePlayerId = 0;
    entry.sourceCardId = source->getId();
    entry.triggers = triggers;
    entry.remembers = true;
    entry.remembered.append(recordObject(remembered));
    return game->addEffectStatic(entry);
}
} // namespace

TEST_F(EffectStaticRememberPlayerTest, SupportCheckForSpellCastAndLandPlayedOnTheRememberedCard)
{
    const QMap<QString, QString> svars{{"Heal", "DB$ GainLife | Defined$ You | LifeAmount$ 2"}};
    const auto reasons = [&svars](const QString &trigger) {
        QMap<QString, QString> all = svars;
        all.insert("T", trigger);
        return rules::EffectStaticSpec::parse(
                   rules::ScriptAbility::parse(
                       "DB$ Effect | Triggers$ T | RememberObjects$ Targeted | ValidTgts$ Card"),
                   all)
            .reasons;
    };
    EXPECT_TRUE(reasons("Mode$ SpellCast | ValidCard$ Card.IsRemembered | ValidActivatingPlayer$ You | Execute$ Heal")
                    .isEmpty());
    EXPECT_TRUE(reasons("Mode$ LandPlayed | ValidCard$ Land.IsRemembered | Execute$ Heal").isEmpty());
    // Still refused: the set read outside `ValidCard$`, and a Phase trigger on a link that remembers cards.
    EXPECT_TRUE(
        reasons("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player.IsRemembered | Execute$ Heal")
            .contains("trigger:remembered"));
    EXPECT_TRUE(reasons("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.IsRemembered | Execute$ Heal")
                    .contains("trigger:remembered"));
}

TEST_F(EffectStaticRememberPlayerTest, SupportCheckForDamageDoneOnARememberedSourceOrTarget)
{
    const QMap<QString, QString> svars{{"Heal", "DB$ GainLife | Defined$ You | LifeAmount$ 2"}};
    const auto reasons = [&svars](const QString &trigger) {
        QMap<QString, QString> all = svars;
        all.insert("T", trigger);
        return rules::EffectStaticSpec::parse(
                   rules::ScriptAbility::parse(
                       "DB$ Effect | Triggers$ T | RememberObjects$ Targeted | ValidTgts$ Creature"),
                   all)
            .reasons;
    };
    EXPECT_TRUE(reasons("Mode$ DamageDone | ValidSource$ Creature.IsRemembered | ValidTarget$ Player | "
                        "CombatDamage$ True | Execute$ Heal")
                    .isEmpty());
    EXPECT_TRUE(
        reasons(
            "Mode$ DamageDone | ValidSource$ Creature.attacking | ValidTarget$ Creature.IsRemembered | Execute$ Heal")
            .isEmpty());
    EXPECT_TRUE(reasons("Mode$ DamageDealtOnce | ValidSource$ Creature.IsRemembered | Execute$ Heal").isEmpty());
    EXPECT_TRUE(reasons("Mode$ DamageDoneOnce | ValidTarget$ Creature.IsRemembered | Execute$ Heal").isEmpty());
    // Still refused: the set named outside the two damage params, or beside another word for it.
    EXPECT_TRUE(
        reasons("Mode$ DamageDone | ValidSource$ Creature.IsRemembered | ValidCard$ Card.IsRemembered | Execute$ Heal")
            .contains("trigger:remembered"));
    EXPECT_TRUE(
        reasons("Mode$ DamageDone | ValidSource$ Creature.IsImprinted | Execute$ Heal").contains("trigger:remembered"));
    EXPECT_TRUE(reasons("Mode$ DamageDone | ValidSource$ Creature.IsRemembered | Execute$ Heal | CombatDamage$ Maybe")
                    .contains("trigger-param:DamageDone.CombatDamage"));
}

TEST_F(EffectStaticRememberPlayerTest, SupportCheckForAPhaseTriggerOnARememberedPlayer)
{
    const QMap<QString, QString> svars{
        {"Heal", "DB$ GainLife | Defined$ You | LifeAmount$ 2"},
        {"T", "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.IsRemembered | Execute$ Heal"}};
    const auto reasons = [&svars](const QString &link) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(link), svars).reasons;
    };
    EXPECT_TRUE(reasons("DB$ Effect | Triggers$ T | RememberObjects$ TriggeredPlayer").isEmpty());
    EXPECT_TRUE(reasons("DB$ Effect | Triggers$ T | ValidTgts$ Player | RememberObjects$ Targeted").isEmpty());
    EXPECT_TRUE(reasons("DB$ Effect | Triggers$ T | ValidTgts$ Opponent | RememberObjects$ Targeted").isEmpty());
    // Cards, nothing, or a mixed target remember no player: the trigger would never know who to watch.
    EXPECT_TRUE(reasons("DB$ Effect | Triggers$ T | ValidTgts$ Creature | RememberObjects$ Targeted")
                    .contains("trigger:remembered"));
    EXPECT_TRUE(reasons("DB$ Effect | Triggers$ T | RememberObjects$ Self").contains("trigger:remembered"));
    EXPECT_TRUE(reasons("DB$ Effect | Triggers$ T").contains("trigger:remembered"));
    // `Any` may be a card or a player since M2-1; with a card-leaves follow-up it can't mean a player.
    EXPECT_TRUE(
        reasons("DB$ Effect | Triggers$ T | ValidTgts$ Any | RememberObjects$ Targeted | ExileOnMoved$ Battlefield")
            .contains("valid:Player"));
    // A printed card, a delayed trigger and a player-only form carrying cards do not know a remembered player.
    EXPECT_TRUE(rules::checkTriggerLine(rules::CardFace(), rules::ScriptAbility::parse(svars.value("T")), false)
                    .contains("trigger:remembered"));
    EXPECT_FALSE(
        rules::EffectStaticSpec::parse(rules::ScriptAbility::parse("DB$ Effect | Triggers$ T | ValidTgts$ Player | "
                                                                   "RememberObjects$ Targeted | ExileOnMoved$ Exile"),
                                       svars)
            .reasons.isEmpty());
}

TEST_F(EffectStaticRememberPlayerTest, CastingTheRememberedCardOffersTheTrigger)
{
    startGame();
    Server_Card *source = put(players[0], "Test Source", ZoneNames::TABLE);
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(kept, nullptr);
    ASSERT_NE(other, nullptr);
    addTriggerEffect(game, source, {"Cast"}, kept);

    auto cast = [&](Server_Card *card) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(0);
        cmd->set_start_zone(ZoneNames::EXILE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(0);
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    };
    cast(other);
    EXPECT_EQ(offers(players[0]).size(), 0) << "a card the effect did not remember";
    cast(kept);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the remembered card, cast from exile";
}

TEST_F(EffectStaticRememberPlayerTest, PlayingTheRememberedLandOffersTheTrigger)
{
    startGame();
    Server_Card *source = put(players[0], "Test Source", ZoneNames::TABLE);
    Server_Card *kept = put(players[0], "Test Land", ZoneNames::HAND);
    Server_Card *other = put(players[0], "Test Land", ZoneNames::HAND);
    ASSERT_NE(kept, nullptr);
    ASSERT_NE(other, nullptr);
    addTriggerEffect(game, source, {"Play"}, kept);

    enter(players[0], other);
    EXPECT_EQ(offers(players[0]).size(), 0) << "a land the effect did not remember";
    enter(players[0], kept);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the remembered land";
}

namespace
{
/// Adds an effect entry that remembers the player @p playerId and carries the source's trigger lines @p triggers.
int addPlayerEffect(Server_Game *game, const Server_Card *source, const QStringList &triggers, int playerId)
{
    EffectStatic entry;
    entry.controllerId = 0;
    entry.sourcePlayerId = 0;
    entry.sourceCardId = source->getId();
    entry.triggers = triggers;
    entry.duration = serverrules::Duration::permanent();
    entry.remembersPlayer = true;
    entry.rememberedPlayers = {playerId};
    return game->addEffectStatic(entry);
}
} // namespace

TEST_F(EffectStaticRememberPlayerTest, PhaseTriggerOffersOnlyAtTheRememberedPlayersStep)
{
    startGame();
    Server_Card *source = put(players[0], "Test Source", ZoneNames::TABLE);
    addPlayerEffect(game, source, {"Untap"}, 1);

    game->setActivePhase(1);
    EXPECT_EQ(offers(players[0]).size(), 0) << "the effect's own upkeep: it remembers the other player";
    game->setActivePlayer(1);
    game->setActivePhase(2);
    game->setActivePhase(1);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the remembered player's upkeep, offered to the effect's controller";
}

TEST_F(EffectStaticRememberPlayerTest, PhaseTriggerWithoutARememberedPlayerNeverOffers)
{
    startGame();
    Server_Card *source = put(players[0], "Test Source", ZoneNames::TABLE);
    addTriggerEffect(game, source, {"Untap"}, put(players[0], "Test Bear", ZoneNames::TABLE));
    game->setActivePlayer(1);
    game->setActivePhase(2);
    game->setActivePhase(1);
    EXPECT_EQ(offers(players[0]).size(), 0) << "an effect that remembers a card has no player to watch";
}

TEST_F(EffectStaticRememberPlayerTest, ATargetedPlayerIsRememberedAndTheirUpkeepOffersTheTrigger)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Hex", ZoneNames::STACK);
    Command_CreateArrow arrowCmd;
    arrowCmd.set_start_player_id(0);
    arrowCmd.set_start_zone(ZoneNames::STACK);
    arrowCmd.set_start_card_id(spell->getId());
    arrowCmd.set_target_player_id(1);
    ResponseContainer arrowRc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrowCmd, arrowRc, arrowGes), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().remembersPlayer);
    EXPECT_EQ(game->getEffectStatics().first().rememberedPlayers, QList<int>{1});

    game->setActivePhase(1);
    EXPECT_EQ(offers(players[0]).size(), 0);
    game->setActivePlayer(1);
    game->setActivePhase(2);
    game->setActivePhase(1);
    EXPECT_EQ(offers(players[0]).size(), 1);

    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "undo takes the remembered player back";
}

TEST_F(EffectStaticRememberPlayerTest, ATargetedPlayerSpellWithNoTargetRefusesAndChangesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Hex", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

namespace
{
constexpr int kDeclareAttackers = 5;
} // namespace

TEST_F(EffectStaticRememberPlayerTest, DamageDoneOffersOnlyForTheRememberedSource)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *source = put(players[0], "Test Source", ZoneNames::TABLE);
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    kept->setPT("2/2");
    other->setPT("2/2");
    addTriggerEffect(game, source, {"Hit"}, kept);
    attackAndDeal(other, nullptr);
    EXPECT_EQ(offers(players[0]).size(), 0) << "combat damage by a creature the effect did not remember";
}

TEST_F(EffectStaticRememberPlayerTest, DamageDoneOffersForTheRememberedSource)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *source = put(players[0], "Test Source", ZoneNames::TABLE);
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::TABLE);
    kept->setPT("2/2");
    addTriggerEffect(game, source, {"Hit"}, kept);
    attackAndDeal(kept, nullptr);
    EXPECT_EQ(offers(players[0]).size(), 1) << "combat damage to a player by the remembered creature";
}

TEST_F(EffectStaticRememberPlayerTest, DamageDoneOffersWhenARememberedTargetIsDamaged)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *source = put(players[0], "Test Source", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *kept = put(players[1], "Test Bear", ZoneNames::TABLE);
    attacker->setPT("2/2");
    kept->setPT("2/2");
    addTriggerEffect(game, source, {"Hurt"}, kept);
    attackAndDeal(attacker, kept);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the remembered creature was dealt combat damage";
}

TEST_F(EffectStaticRememberPlayerTest, DamageDoneIgnoresAnUnrememberedTarget)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *source = put(players[0], "Test Source", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *kept = put(players[0], "Test Land", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    attacker->setPT("2/2");
    blocker->setPT("2/2");
    addTriggerEffect(game, source, {"Hurt"}, kept);
    attackAndDeal(attacker, blocker);
    EXPECT_EQ(offers(players[0]).size(), 0) << "the blocker is not the remembered card";
}

// ---- F3-8: delayed triggers that remember the event's card or the source's imprints ----

TEST(EffectStaticRememberDelayedForms, DelayedTriggerAcceptsTheTriggeringCardAndImprintedLKI)
{
    const QMap<QString, QString> svars = {
        {"Kill", "DB$ Destroy | Defined$ Remembered"},
        {"Return", "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield"},
        {"Card",
         "DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | RememberObjects$ TriggeredCardLKICopy | Execute$ "
         "Kill"},
        {"Imprint",
         "DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | RememberObjects$ ImprintedLKI | Execute$ Return"},
        {"Cast", "DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Card | RememberObjects$ "
                 "TriggeredNewCardLKICopy | Execute$ Kill"},
    };
    const auto parse = [&svars](const char *name) {
        return rules::DelayedTriggerSpec::parse(rules::ScriptAbility::parse(svars.value(name)), svars);
    };
    const rules::DelayedTriggerSpec card = parse("Card");
    EXPECT_TRUE(card.supported()) << card.reasons.join(",").toStdString();
    EXPECT_EQ(card.triggeredObject, rules::DelayedTriggerSpec::TriggeredObject::Card);
    const rules::DelayedTriggerSpec imprint = parse("Imprint");
    EXPECT_TRUE(imprint.supported()) << imprint.reasons.join(",").toStdString();
    EXPECT_EQ(imprint.rememberObjects, QStringLiteral("ImprintedLKI"));
    // The event forms stay Phase-only: a SpellCast delayed trigger naming one is refused.
    const rules::DelayedTriggerSpec cast = parse("Cast");
    EXPECT_FALSE(cast.supported());
    EXPECT_TRUE(cast.reasons.contains(QStringLiteral("delayed:RememberObjects.TriggeredNewCardLKICopy.SpellCast")))
        << cast.reasons.join(",").toStdString();
}

TEST_F(EffectStaticRememberPlayerTest, DelayedTriggerCarriesTheEnteringCardAndUndoRemovesIt)
{
    startGame();
    Server_Card *inHand = put(players[0], "Test Echo", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    Server_Card *echo = enter(players[0], inHand);
    ASSERT_NE(echo, nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().delayed);
    ASSERT_EQ(game->getEffectStatics().first().remembered.size(), 1);

    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "undo takes the delayed trigger back";

    // Resolving the offer again registers it; the end step then bounces the remembered card, undoably.
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges2), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges3), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::HAND)->getCards().contains(echo));

    GameEventStorage undoGes2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, undoGes2), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().contains(echo));
}

TEST_F(EffectStaticRememberPlayerTest, DelayedTriggerFollowsTheDyingCardToTheGraveyard)
{
    startGame();
    Server_Card *phoenix = put(players[0], "Test Phoenix", ZoneNames::TABLE);
    ASSERT_NE(phoenix, nullptr);
    moveAndOffer(game, phoenix, ZoneNames::GRAVE);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(game->getEffectStatics().first().remembered.size(), 1)
        << "the card in the graveyard is the one the trigger was about";

    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges2), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::HAND)->getCards().contains(phoenix));
}

TEST_F(EffectStaticRememberPlayerTest, ImprintedCardIsCarriedAndReturnedAtEndOfTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *inHand = put(players[0], "Test Snare", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(inHand, nullptr);
    ASSERT_NE(enter(players[0], inHand), nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    ASSERT_EQ(arrowToCard(players[0], offer, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::EXILE)->getCards().contains(bear));
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().delayed);
    ASSERT_EQ(game->getEffectStatics().first().remembered.size(), 1)
        << "the exiled card the source imprinted is what the trigger carries";

    game->setActivePhase(10);
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), ges2), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::TABLE)->getCards().contains(bear));

    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, undoGes), Response::RespOk);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::EXILE)->getCards().contains(bear));
}
