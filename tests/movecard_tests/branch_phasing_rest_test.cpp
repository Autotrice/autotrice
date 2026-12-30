/** @file branch_phasing_rest_test.cpp
 *  @brief BRANCH-PHASING: a Branch with its own target or an attacking-creature condition, the Phases forms "each
 *         creature target player controls", the phasing swap and the blocking creature, and ProtectionAll for a player
 *         and for the colours of a target. The scripts are invented cards that reuse the Forge text.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QByteArray>
#include <QFile>
#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/player_spec.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"rancid_earth",
     "Name:Test Sorcery Alpha\n"
     "ManaCost:1 B B\n"
     "Types:Sorcery\n"
     "A:SP$ Branch | ValidTgts$ Land | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE7 | "
     "TrueSubAbility$ ThreshDestroy | FalseSubAbility$ Destroy | SpellDescription$ Destroy target land. "
     "Threshold — If there are seven or more cards in your graveyard, instead destroy that land and CARDNAME "
     "deals 1 damage to each creature and each player.\n"
     "SVar:Destroy:DB$ Destroy | Defined$ Targeted\n"
     "SVar:ThreshDestroy:DB$ Destroy | Defined$ Targeted | SubAbility$ DBRancidDamage\n"
     "SVar:DBRancidDamage:DB$ DamageAll | NumDmg$ 1 | ValidCards$ Creature | ValidPlayers$ Player\n"
     "SVar:X:Count$ValidGraveyard Card.YouOwn\n"},
    {"thought_stalker_warlock",
     "Name:Test Creature Bravo\n"
     "ManaCost:2 B\n"
     "Types:Creature Lizard Warlock\n"
     "PT:2/2\n"
     "K:Menace\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigBranch "
     "| TriggerDescription$ When CARDNAME enters, choose target opponent. If they lost life this turn, they "
     "reveal their hand, you choose a nonland card from it, and they discard that card. Otherwise, they discard "
     "a card.\n"
     "SVar:TrigBranch:DB$ Branch | ValidTgts$ Opponent | BranchConditionSVar$ X | BranchConditionSVarCompare$ "
     "GT0 | TrueSubAbility$ DBDuress | FalseSubAbility$ DBDiscard\n"
     "SVar:DBDuress:DB$ Discard | Defined$ TargetedPlayer | Mode$ RevealYouChoose | DiscardValid$ Card.nonLand "
     "| NumCards$ 1\n"
     "SVar:DBDiscard:DB$ Discard | Defined$ TargetedPlayer | Mode$ TgtChoose | NumCards$ 1\n"
     "SVar:X:TargetedPlayer$LifeLostThisTurn\n"},
    {"anduril_flame_of_the_west",
     "Name:Test Equipment Charlie\n"
     "ManaCost:3\n"
     "Types:Legendary Artifact Equipment\n"
     "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 3 | AddToughness$ 1 | "
     "AddSVar$ AE | Description$ Equipped creature gets +3/+1.\n"
     "T:Mode$ Attacks | ValidCard$ Card.AttachedBy | Execute$ TrigBranch | TriggerDescription$ Whenever "
     "equipped creature attacks, create two tapped 1/1 white Spirit creature tokens with flying. If that "
     "creature is legendary, instead create two of those tokens that are tapped and attacking.\n"
     "SVar:TrigBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ EQ1 | TrueSubAbility$ "
     "Legendary | FalseSubAbility$ NonLegendary\n"
     "SVar:Legendary:DB$ Token | TokenAmount$ 2 | TokenScript$ w_1_1_spirit_flying | TokenOwner$ You | "
     "TokenTapped$ True | TokenAttacking$ True\n"
     "SVar:NonLegendary:DB$ Token | TokenAmount$ 2 | TokenScript$ w_1_1_spirit_flying | TokenOwner$ You | "
     "TokenTapped$ True\n"
     "SVar:X:TriggeredAttacker$Valid Card.Legendary\n"
     "SVar:AE:SVar:HasAttackEffect:TRUE\n"
     "K:Equip:2\n"},
    {"time_and_tide",
     "Name:Test Instant Delta\n"
     "ManaCost:U U\n"
     "Types:Instant\n"
     "A:SP$ Phases | AllValid$ Creature.hasKeywordPhasing,Card.phasedOutCreature | PhaseInOrOut$ True | "
     "SpellDescription$ Simultaneously, all phased-out creatures phase in and all creatures with phasing phase "
     "out.\n"},
    {"galadriels_dismissal",
     "Name:Test Instant Echo\n"
     "ManaCost:W\n"
     "Types:Instant\n"
     "K:Kicker:2 W\n"
     "A:SP$ Phases | ValidTgts$ Creature | TargetMin$ X | TargetMax$ X | IsCurse$ True | SubAbility$ "
     "DBPhaseOutAll | SpellDescription$ Target creature phases out. If this spell was kicked, each creature "
     "target player controls phases out instead. (Treat phased-out creatures and anything attached to them as "
     "though they don't exist until their controller's next turn.)\n"
     "SVar:DBPhaseOutAll:DB$ Phases | ValidTgts$ Player | TargetMin$ Y | TargetMax$ Y | AllValid$ "
     "Creature.TargetedPlayerCtrl | Condition$ Kicked\n"
     "SVar:X:Count$Kicked.0.1\n"
     "SVar:Y:Count$Kicked.1.0\n"},
    {"dream_fighter",
     "Name:Test Creature Foxtrot\n"
     "ManaCost:2 U\n"
     "Types:Creature Human Soldier\n"
     "PT:1/1\n"
     "T:Mode$ AttackerBlockedByCreature | ValidCard$ Creature | ValidBlocker$ Card.Self | TriggerZones$ "
     "Battlefield | Execute$ TrigPhaseAttacker | TriggerDescription$ Whenever CARDNAME blocks or becomes "
     "blocked by a creature, CARDNAME and that creature phase out.\n"
     "T:Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocker$ Creature | TriggerZones$ "
     "Battlefield | Execute$ TrigPhaseBlocker | Secondary$ True | TriggerDescription$ Whenever CARDNAME blocks "
     "or becomes blocked by a creature, CARDNAME and that creature phase out.\n"
     "SVar:TrigPhaseAttacker:DB$ Phases | Defined$ TriggeredAttackerLKICopy | SubAbility$ DBPhaseSelf\n"
     "SVar:TrigPhaseBlocker:DB$ Phases | Defined$ TriggeredBlockerLKICopy | SubAbility$ DBPhaseSelf\n"
     "SVar:DBPhaseSelf:DB$ Phases | Defined$ Self\n"},
    {"sehts_tiger",
     "Name:Test Creature Golf\n"
     "ManaCost:2 W W\n"
     "Types:Creature Cat\n"
     "PT:3/3\n"
     "K:Flash\n"
     "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChoose | "
     "TriggerDescription$ When CARDNAME enters, you gain protection from the color of your choice until end of "
     "turn.\n"
     "SVar:TrigChoose:DB$ ChooseColor | Defined$ You | AILogic$ MostProminentAttackers | SubAbility$ "
     "SehtsProtection\n"
     "SVar:SehtsProtection:DB$ ProtectionAll | ValidPlayers$ You | Gains$ ChosenColor\n"},
    {"eowyn_fearless_knight",
     "Name:Test Creature Hotel\n"
     "ManaCost:2 R W\n"
     "Types:Legendary Creature Human Knight\n"
     "PT:3/4\n"
     "K:Haste\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile "
     "| TriggerDescription$ When CARDNAME enters, exile target creature an opponent controls with greater "
     "power. Legendary creatures you control gain protection from each of that creature's colors until end of turn.\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ "
     "Creature.OppCtrl+powerGTX | TgtPrompt$ Select target creature an opponent controls with greater power | "
     "SubAbility$ DBProtection\n"
     "SVar:DBProtection:DB$ ProtectionAll | ValidCards$ Creature.YouCtrl+Legendary | Gains$ TargetedCardColor\n"
     "SVar:X:Count$CardPower\n"},
    {"samite_elder",
     "Name:Test Creature India\n"
     "ManaCost:2 W\n"
     "Types:Creature Human Cleric\n"
     "PT:1/2\n"
     "A:AB$ ProtectionAll | Cost$ T | ValidCards$ Creature.YouCtrl | ValidTgts$ Permanent.YouCtrl | TgtPrompt$ "
     "Select target permanent you control | Gains$ TargetedCardColor | StackDescription$ SpellDescription | "
     "SpellDescription$ Creatures you control gain protection from the colors of target permanent you control "
     "until end of turn.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:B R\nTypes:Creature Giant\nPT:6/6\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:4/4\n"},
    {"hero", "Name:Test Hero\nManaCost:W\nTypes:Legendary Creature Human\nPT:1/1\n"},
    {"phaser", "Name:Test Phaser\nManaCost:U\nTypes:Creature Illusion\nPT:1/1\nK:Phasing\n"},
    {"cloak", "Name:Test Cloak\nManaCost:1\nTypes:Artifact Equipment\n"},
    {"redquake", "Name:Test Red Quake\nManaCost:2 R\nTypes:Sorcery\n"
                 "A:SP$ DamageAll | ValidPlayers$ Player | NumDmg$ 2\n"},
    {"blackquake", "Name:Test Black Quake\nManaCost:2 B\nTypes:Sorcery\n"
                   "A:SP$ DamageAll | ValidPlayers$ Player | NumDmg$ 2\n"},
    {"redbolt", "Name:Test Red Bolt\nManaCost:R\nTypes:Instant\n"
                "A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 3\n"},
    {"blackbolt", "Name:Test Black Bolt\nManaCost:B\nTypes:Instant\n"
                  "A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 3\n"},
    {"massphase", "Name:Test Mass Phase\nManaCost:2 U\nTypes:Instant\nA:SP$ Phases | AllValid$ Creature\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Sorcery Alpha", "Test Creature Bravo", "Test Equipment Charlie", "Test Instant Delta",
          "Test Instant Echo", "Test Creature Foxtrot", "Test Creature Golf", "Test Creature Hotel",
          "Test Creature India", "Test Giant", "Test Golem", "Test Hero", "Test Phaser", "Test Cloak", "Test Red Quake",
          "Test Black Quake", "Test Red Bolt", "Test Black Bolt", "Test Mass Phase"}) {
        deck.addCard(QString::fromUtf8(name), "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BranchPhasingRestTest : public ::testing::Test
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

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, QString::fromUtf8(text));
        }
        server.library.addTokenScript("w_1_1_spirit_flying", "Name:Spirit Token\nManaCost:no cost\nColors:white\n"
                                                             "Types:Creature Spirit\nPT:1/1\nK:Flying\n");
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk) << refusal;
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
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk)
                    << refusal;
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

    /// Moves @p card between two zones, which may belong to different players, outside any command.
    static void
    move(Server_Player *from, const char *fromZone, Server_Card *card, Server_Player *to, const char *toZone)
    {
        CardToMove item;
        item.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(from->moveCard(ges, zone(from, fromZone), {&item}, zone(to, toZone), 0, 0), Response::RespOk)
            << refusal;
        ASSERT_TRUE(zone(to, toZone)->getCards().contains(card));
    }

    static inline std::string refusal; ///< the reasons in the last command's notices, shown when a test fails

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        refusal.clear();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                refusal += event.GetExtension(Event_GameLogNotice::ext).reason() + "; ";
            }
        }
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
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

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Puts @p name on player 0's battlefield and declares it against @p defender.
    Server_Card *attacker(const QString &name, int defender = 1, int defenderCard = -1)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        EXPECT_EQ(declare(players[0], card, defender, defenderCard), Response::RespOk) << refusal;
        return card;
    }

    /// Player 0 attacks with @p name, player 1 blocks it with @p blockers; everything is confirmed.
    Server_Card *blockedAttack(const QString &name, const QList<Server_Card *> &blockers)
    {
        game->setActivePhase(kDeclareAttackers);
        Server_Card *card = attacker(name);
        EXPECT_EQ(confirm(players[0]), Response::RespOk) << refusal;
        game->setActivePhase(kDeclareBlockers);
        for (const Server_Card *blocker : blockers) {
            EXPECT_EQ(block(players[1], blocker, card), Response::RespOk) << refusal;
        }
        EXPECT_EQ(confirmBlockers(players[1]), Response::RespOk) << refusal;
        return card;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int count(Server_Player *player, const char *name)
    {
        return int(zone(player, name)->getCards().size());
    }

    Response::ResponseCode
    arrow(Server_Player *from, const Server_Card *source, Server_Player *to, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (card) {
            cmd->set_target_zone(ZoneNames::TABLE);
            cmd->set_target_card_id(card->getId());
        }
        return send(from, command);
    }

    Response::ResponseCode loseLife(Server_Player *player, int amount)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(Server_Player::LIFE_COUNTER_ID);
        cmd->set_delta(-amount);
        return send(player, command);
    }

    /// Puts @p name from the hand onto the battlefield with a client's move, so its triggers are offered.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        const Server_Card *card = place(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(player, command), Response::RespOk) << refusal;
        for (Server_Card *permanent : zone(player, ZoneNames::TABLE)->getCards()) {
            if (permanent->getName() == name) {
                return permanent;
            }
        }
        ADD_FAILURE() << "did not enter: " << name.toStdString();
        return nullptr;
    }

    int responder() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->responderId : -1;
    }

    /// Answers the open question with the option labelled @p label, or the first option.
    Response::ResponseCode answer(const QString &label = {})
    {
        if (!game->getPendingResolve()) {
            ADD_FAILURE() << "no question is open";
            return Response::RespInternalError;
        }
        const auto options = game->getPendingResolve()->spec.options;
        unsigned pick = 0;
        for (int i = 0; i < options.size(); ++i) {
            if (!label.isEmpty() && options[i].label.compare(label, Qt::CaseInsensitive) == 0) {
                pick = unsigned(i);
            }
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(game->getPendingResolve()->promptId);
        cmd->add_option(pick);
        return send(qobject_cast<Server_Player *>(game->getPlayers().value(responder())), command);
    }

    /// The protections until end of turn on @p card (or on the player when null), sorted.
    QStringList protections(const Server_Player *player, const Server_Card *card) const
    {
        QStringList found;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.targetPlayerId == player->getPlayerId() && buff.targetCardId == (card ? card->getId() : -1)) {
                found.append(buff.addKeywords);
            }
        }
        found.sort();
        return found;
    }
};

rules::FaceSupport supportOf(const QString &text)
{
    return rules::checkSupport(rules::CardScript::parse(text).faces.value(0));
}

TEST(BranchPhasingRestSupport, TheRealCardsAreFullyAutomated)
{
    for (int i = 0; i < 9; ++i) { // the real cards come first in kScripts
        const rules::FaceSupport support = supportOf(QString::fromUtf8(kScripts[i][1]));
        EXPECT_FALSE(support.vetoed) << kScripts[i][0];
        for (const auto &ability : support.abilities) {
            EXPECT_TRUE(ability.supported) << kScripts[i][0] << ": " << ability.reasons.join(", ").toStdString();
        }
    }
}

TEST(BranchPhasingRestSupport, NearbyFormsStayManual)
{
    const auto reasons = [](const char *text) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(text)));
    };
    // A plain selector is read since #3170; one that reads the source card itself is not.
    EXPECT_EQ(reasons("DB$ Phases | AllValid$ Creature"), QStringList{});
    EXPECT_TRUE(reasons("DB$ Phases | AllValid$ Creature.Self").contains("param:Phases.AllValid"));
    EXPECT_TRUE(reasons("DB$ Phases | Defined$ Self | PhaseInOrOut$ True").contains("param:Phases.PhaseInOrOut"));
    EXPECT_TRUE(reasons("DB$ Phases | AllValid$ Creature | PhaseInOrOut$ True").contains("param:Phases.AllValid"));
    EXPECT_TRUE(reasons("DB$ Phases | ValidTgts$ Player").contains("valid:Player"));
    EXPECT_TRUE(reasons("DB$ Phases | ValidTgts$ Creature | AllValid$ Creature.TargetedPlayerCtrl")
                    .contains("param:Phases.AllValid"));
    EXPECT_TRUE(reasons("DB$ ProtectionAll | ValidPlayers$ Enchanted | Gains$ red")
                    .contains("param:ProtectionAll.ValidPlayers"));
    EXPECT_TRUE(reasons("DB$ ProtectionAll | ValidCards$ Creature | ValidTgts$ Creature | Gains$ red")
                    .contains("targets:ProtectionAll"));
    EXPECT_TRUE(reasons("DB$ ProtectionAll | ValidCards$ Creature | ValidTgts$ Player | Gains$ TargetedCardColor")
                    .contains("targets:ProtectionAll"));
    EXPECT_TRUE(reasons("DB$ ProtectionAll | Gains$ red").contains("valid:ProtectionAll.nothing-valid"));
}

TEST(BranchPhasingRestSupport, TheAttackerConditionIsReadOnlyWhereTheAttackerIsTheTriggeringCard)
{
    const QString chain = " | ValidCard$ Card.Self | Execute$ TrigBranch\n"
                          "SVar:TrigBranch:DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ Gain\n"
                          "SVar:Gain:DB$ GainLife | LifeAmount$ 1\nSVar:X:TriggeredAttacker$Valid Card.Legendary\n";
    const QString head = "Name:T\nManaCost:G\nTypes:Creature Wolf\nPT:2/2\nT:Mode$ ";
    EXPECT_TRUE(supportOf(head + "Attacks" + chain).abilities.value(0).supported);
    // A Blocks trigger's card is the blocker, so the condition is not rewritten onto it; TriggeredAttacker is the
    // creature blocked, which the offer record holds, so the plain form is read as it is.
    const rules::FaceSupport blocks = supportOf(head + "Blocks" + chain);
    ASSERT_FALSE(blocks.abilities.isEmpty());
    EXPECT_TRUE(blocks.abilities[0].supported);
    EXPECT_FALSE(blocks.abilities[0].reasons.contains("param:Branch.BranchConditionSVar"));
}

TEST_F(BranchPhasingRestTest, BranchTargetIsSharedByBothSides)
{
    for (const bool threshold : {false, true}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Card *land = place(players[1], "Forest", ZoneNames::TABLE);
        Server_Card *other = place(players[1], "Forest", ZoneNames::TABLE);
        for (int i = 0; i < (threshold ? 7 : 6); ++i) {
            place(players[0], "Forest", ZoneNames::GRAVE);
        }
        Server_Card *spell = place(players[0], "Test Sorcery Alpha", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, players[1], land), Response::RespOk) << refusal;
        ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << refusal;
        EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::GRAVE));
        EXPECT_EQ(other->getZone()->getName(), QString(ZoneNames::TABLE));
        for (Server_Player *player : players) {
            EXPECT_EQ(life(player), threshold ? 39 : 40);
        }
        ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
        EXPECT_EQ(count(players[1], ZoneNames::TABLE), 2);
        for (Server_Player *player : players) {
            EXPECT_EQ(life(player), 40);
        }
    }
}

TEST_F(BranchPhasingRestTest, BranchWithoutItsTargetChangesNothing)
{
    startGame();
    Server_Card *land = place(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Sorcery Alpha", ZoneNames::STACK);
    EXPECT_NE(resolveCmd(players[0], spell), Response::RespOk) << refusal;
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(BranchPhasingRestTest, BranchConditionReadsTheTargetedPlayer)
{
    for (const bool lostLife : {false, true}) {
        delete game;
        game = nullptr;
        startGame();
        ASSERT_EQ(loseLife(players[lostLife ? 1 : 2], 1), Response::RespOk); // another player's loss doesn't count
        place(players[1], "Forest", ZoneNames::HAND); // several cards, so there is something to choose
        place(players[1], "Test Bear", ZoneNames::HAND);
        place(players[1], "Test Golem", ZoneNames::HAND);
        enter(players[0], "Test Creature Bravo");
        ASSERT_EQ(offers(players[0]).size(), 1);
        Server_Card *offer = offers(players[0]).first();
        ASSERT_EQ(arrow(players[0], offer, players[1], nullptr), Response::RespOk) << refusal;
        const int hand = count(players[1], ZoneNames::HAND);
        resolveCmd(players[0], offer);
        EXPECT_TRUE(game->getPendingResolve()) << refusal;
        // Revealed: the caster picks a nonland card. Otherwise the opponent discards a card of their choice.
        ASSERT_EQ(responder(), players[lostLife ? 0 : 1]->getPlayerId());
        ASSERT_EQ(answer(), Response::RespOk) << refusal;
        EXPECT_EQ(count(players[1], ZoneNames::HAND), hand - 1);
        ASSERT_EQ(count(players[1], ZoneNames::GRAVE), 1);
        if (lostLife) {
            EXPECT_NE(zone(players[1], ZoneNames::GRAVE)->getCards().first()->getName(), QString("Forest"));
        }
        ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
        EXPECT_EQ(count(players[1], ZoneNames::HAND), hand);
    }
}

TEST_F(BranchPhasingRestTest, BranchConditionReadsTheAttackingCreature)
{
    for (const bool legendary : {false, true}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Card *creature = place(players[0], legendary ? "Test Hero" : "Test Bear", ZoneNames::TABLE);
        Server_Card *sword = place(players[0], QString::fromUtf8("Test Equipment Charlie"), ZoneNames::TABLE);
        sword->setParentCard(creature);
        game->setActivePhase(kDeclareAttackers);
        ASSERT_EQ(declare(players[0], creature, 1), Response::RespOk) << refusal;
        ASSERT_EQ(confirm(players[0]), Response::RespOk) << refusal;
        ASSERT_EQ(offers(players[0]).size(), 1);
        ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk) << refusal;
        EXPECT_EQ(game->getPendingResolve() != nullptr, legendary); // which player the tokens attack (CR 508.4)
        for (int i = 0; i < 4 && game->getPendingResolve(); ++i) {
            ASSERT_EQ(answer(), Response::RespOk) << refusal;
        }
        int spirits = 0;
        for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (card != creature && card != sword) {
                ++spirits;
                EXPECT_TRUE(card->getTapped());
                EXPECT_EQ(card->getAttacking(), legendary);
            }
        }
        EXPECT_EQ(spirits, 2) << refusal;
        ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
        EXPECT_EQ(count(players[0], ZoneNames::TABLE), 2);
    }
}

TEST_F(BranchPhasingRestTest, TheSwapPhasesBothGroupsAtOnceForEveryPlayerAndUndoes)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *cloak = place(players[0], "Test Cloak", ZoneNames::TABLE);
    cloak->setParentCard(bear);
    Server_Card *plain = place(players[0], "Test Golem", ZoneNames::TABLE);
    Server_Card *out = place(players[1], "Test Phaser", ZoneNames::TABLE);
    Server_Card *in = place(players[2], "Test Phaser", ZoneNames::TABLE);
    Server_Card *land = place(players[2], "Forest", ZoneNames::TABLE);
    bear->setPhasedOut(true);
    cloak->setPhasedOut(true, true);
    out->setPhasedOut(true);
    land->setPhasedOut(true);
    Server_Card *spell = place(players[0], "Test Instant Delta", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << refusal;
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_FALSE(cloak->getPhasedOut());
    EXPECT_FALSE(out->getPhasedOut()); // it phased in: the same effect doesn't phase it out again
    EXPECT_TRUE(in->getPhasedOut());
    EXPECT_FALSE(plain->getPhasedOut());
    EXPECT_TRUE(land->getPhasedOut()); // not a creature
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_FALSE(bear->getPhasedOutIndirectly());
    EXPECT_TRUE(cloak->getPhasedOutIndirectly());
    EXPECT_TRUE(out->getPhasedOut());
    EXPECT_FALSE(in->getPhasedOut());
}

TEST_F(BranchPhasingRestTest, EveryCreaturePhasesOutForEveryPlayerAndUndoes)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *cloak = place(players[0], "Test Cloak", ZoneNames::TABLE);
    cloak->setParentCard(bear);
    Server_Card *theirs = place(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *land = place(players[2], "Forest", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Mass Phase", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << refusal;
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_TRUE(cloak->getPhasedOutIndirectly()) << "it goes with the creature it is attached to";
    EXPECT_TRUE(theirs->getPhasedOut());
    EXPECT_FALSE(land->getPhasedOut());
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
    EXPECT_FALSE(bear->getPhasedOut());
    EXPECT_FALSE(cloak->getPhasedOut());
    EXPECT_FALSE(theirs->getPhasedOut());
}

TEST_F(BranchPhasingRestTest, UndoOfTheSwapIsRefusedWhenACreaturePhasedOutAgain)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *phaser = place(players[2], "Test Phaser", ZoneNames::TABLE);
    bear->setPhasedOut(true);
    ASSERT_EQ(resolveCmd(players[0], place(players[0], "Test Instant Delta", ZoneNames::STACK)), Response::RespOk)
        << refusal;
    ASSERT_FALSE(bear->getPhasedOut());
    bear->setPhasedOut(true);
    EXPECT_NE(undoCmd(players[0]), Response::RespOk) << refusal;
    EXPECT_TRUE(phaser->getPhasedOut()); // the refusal changed nothing
}

TEST_F(BranchPhasingRestTest, UnkickedPhasesOutTheTargetCreatureKickedThePlayersCreatures)
{
    for (const bool kicked : {false, true}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
        Server_Card *golem = place(players[1], "Test Golem", ZoneNames::TABLE);
        Server_Card *land = place(players[1], "Forest", ZoneNames::TABLE);
        Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *third = place(players[2], "Test Bear", ZoneNames::TABLE);
        Server_Card *spell = place(players[0], "Test Instant Echo", ZoneNames::STACK);
        spell->setKickerPaid(kicked ? 1 : 0, false);
        ASSERT_EQ(arrow(players[0], spell, players[1], kicked ? nullptr : bear), Response::RespOk) << refusal;
        ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk) << refusal;
        EXPECT_TRUE(bear->getPhasedOut());
        EXPECT_EQ(golem->getPhasedOut(), kicked);
        EXPECT_FALSE(land->getPhasedOut());
        EXPECT_FALSE(mine->getPhasedOut());
        EXPECT_FALSE(third->getPhasedOut());
        ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
        EXPECT_FALSE(bear->getPhasedOut());
        EXPECT_FALSE(golem->getPhasedOut());
    }
}

TEST_F(BranchPhasingRestTest, TheBlockerAndTheBlockedCreaturePhaseOut)
{
    startGame();
    Server_Card *blocker = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *fighter = blockedAttack("Test Creature Foxtrot", {blocker});
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk) << refusal;
    EXPECT_TRUE(blocker->getPhasedOut());
    EXPECT_TRUE(fighter->getPhasedOut());
    EXPECT_FALSE(other->getPhasedOut());
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
    EXPECT_FALSE(blocker->getPhasedOut());
    EXPECT_FALSE(fighter->getPhasedOut());
    EXPECT_TRUE(fighter->getAttacking());
}

TEST_F(BranchPhasingRestTest, APlayerGainsProtectionFromTheChosenColor)
{
    startGame();
    enter(players[0], "Test Creature Golf");
    ASSERT_EQ(offers(players[0]).size(), 1);
    resolveCmd(players[0], offers(players[0]).first());
    ASSERT_EQ(answer("red"), Response::RespOk) << refusal;
    EXPECT_EQ(protections(players[0], nullptr), QStringList{"Protection:Card.Red"});
    EXPECT_TRUE(protections(players[1], nullptr).isEmpty());

    // CR 702.16b: no red spell can target that player; a black one can.
    Server_Card *red = place(players[1], "Test Red Bolt", ZoneNames::STACK);
    arrow(players[1], red, players[0], nullptr);
    resolveCmd(players[1], red);
    EXPECT_EQ(life(players[0]), 40);
    Server_Card *black = place(players[1], "Test Black Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], black, players[0], nullptr), Response::RespOk) << refusal;
    ASSERT_EQ(resolveCmd(players[1], black), Response::RespOk) << refusal;
    EXPECT_EQ(life(players[0]), 37);

    // CR 702.16e: damage from a red source is prevented, for that player only.
    ASSERT_EQ(resolveCmd(players[1], place(players[1], "Test Red Quake", ZoneNames::STACK)), Response::RespOk)
        << refusal;
    EXPECT_EQ(life(players[0]), 37);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[2]), 38);
    ASSERT_EQ(resolveCmd(players[1], place(players[1], "Test Black Quake", ZoneNames::STACK)), Response::RespOk)
        << refusal;
    EXPECT_EQ(life(players[0]), 35);

    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(send(players[0], next), Response::RespOk) << refusal;
    EXPECT_TRUE(protections(players[0], nullptr).isEmpty()); // until end of turn
}

TEST_F(BranchPhasingRestTest, UndoTakesThePlayersProtectionAway)
{
    startGame();
    enter(players[0], "Test Creature Golf");
    resolveCmd(players[0], offers(players[0]).value(0));
    ASSERT_EQ(answer("red"), Response::RespOk) << refusal;
    ASSERT_FALSE(protections(players[0], nullptr).isEmpty());
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
    EXPECT_TRUE(protections(players[0], nullptr).isEmpty());
}

TEST_F(BranchPhasingRestTest, ProtectionFromTheColorsOfTheExiledTarget)
{
    startGame();
    Server_Card *hero = place(players[0], "Test Hero", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *giant = place(players[1], "Test Giant", ZoneNames::TABLE);
    Server_Card *eowyn = enter(players[0], QString::fromUtf8("Test Creature Hotel"));
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    ASSERT_EQ(arrow(players[0], offer, players[1], giant), Response::RespOk) << refusal;
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk) << refusal;
    EXPECT_EQ(giant->getZone()->getName(), QString(ZoneNames::EXILE));
    const QStringList both = {"Protection:Card.Black", "Protection:Card.Red"};
    EXPECT_EQ(protections(players[0], hero), both);
    EXPECT_EQ(protections(players[0], eowyn), both);
    EXPECT_TRUE(protections(players[0], bear).isEmpty()); // not legendary
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
    EXPECT_TRUE(protections(players[0], hero).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1);
}

TEST_F(BranchPhasingRestTest, ProtectionFromTheColorsOfTheAbilitysTarget)
{
    for (const bool colorless : {false, true}) {
        delete game;
        game = nullptr;
        startGame();
        Server_Card *elder = place(players[0], "Test Creature India", ZoneNames::TABLE);
        elder->setSummoningSick(false);
        Server_Card *target = place(players[0], colorless ? "Test Golem" : "Test Giant", ZoneNames::TABLE);
        Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(elder->getId());
        cmd->set_ability_index(0);
        ASSERT_EQ(send(players[0], command), Response::RespOk) << refusal;
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(arrow(players[0], ability, players[0], target), Response::RespOk) << refusal;
        ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk) << refusal;
        const QStringList expected =
            colorless ? QStringList() : QStringList{"Protection:Card.Black", "Protection:Card.Red"};
        EXPECT_EQ(protections(players[0], elder), expected);
        EXPECT_EQ(protections(players[0], target), expected);
        EXPECT_TRUE(protections(players[1], theirs).isEmpty());
        if (!colorless) {
            ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusal;
            EXPECT_TRUE(protections(players[0], elder).isEmpty());
        }
    }
}

} // namespace
