/** @file blitz_test.cpp
 *  @brief #2982: a creature cast for its blitz cost (CR 702.152) is sacrificed at the next end step and draws its card
 *         however it dies; one cast normally, or not cast at all, does neither. What the server can't see or run (a
 *         blitz paid by hand or given by another card) is left to the player with a notice.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng;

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            seen.append(event);
        }
    }
    QList<GameEvent> seen; ///< every game event this client was sent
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
    {"ogre", "Name:Test Ogre\nManaCost:3 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"blitzer", "Name:Test Blitzer\nManaCost:4 G\nTypes:Creature Human\nPT:2/2\nK:Blitz:1 G\n"},
    {"omen", "Name:Test Omen\nManaCost:1 B\nTypes:Creature Rat\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
             "Execute$ TrigDraw | TriggerDescription$ When this creature dies, draw a card.\n"
             "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"kill", "Name:Test Kill\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"exile", "Name:Test Exile\nManaCost:W\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile\n"},
    {"bounce", "Name:Test Bounce\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand\n"},
    {"tuck", "Name:Test Tuck\nManaCost:W\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Library | "
             "LibraryPosition$ 0\n"},
    {"purge", "Name:Test Purge\nManaCost:2 B\nTypes:Sorcery\nA:SP$ SacrificeAll | ValidCards$ Creature\n"},
    {"steal", "Name:Test Steal\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"clone", "Name:Test Twin\nManaCost:3 U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature\n"},
    {"echo", "Name:Test Echo\nManaCost:U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Creature | TargetType$ Spell\n"},
    {"wash", "Name:Test Wash\nManaCost:2 U\nTypes:Sorcery\n"
             "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Hand\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ Animate | ValidTgts$ Creature | Power$ 4 | Toughness$ 4 | Duration$ Permanent | AtEOT$ Destroy\n"},
    {"altar", "Name:Test Altar\nManaCost:3\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ C | Amount$ 2\n"},
    {"offering", "Name:Test Offering\nManaCost:4 B\nTypes:Instant\n"
                 "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ Sac<1/Creature> | "
                 "Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"giver", "Name:Test Giver\nManaCost:2 R\nTypes:Creature Devil\nPT:3/3\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl+wasCast | AffectedZone$ Stack | "
              "AddKeyword$ Blitz:CardManaCost:Spell.Creature+cmcGE4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Ogre", "Test Blitzer", "Test Omen", "Test Bounce", "Test Tuck",
                             "Test Purge", "Test Kill", "Test Bolt", "Test Exile", "Test Steal", "Test Twin",
                             "Test Echo", "Test Giver", "Test Wash", "Test Doom", "Test Altar", "Test Offering"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kEndStep = 10;

class BlitzTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode code = send(player, command, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Pays for @p spell from a pool of @p green green mana; @p alt picks the blitz cost.
    Response_PayCost pay(Server_Player *player, const Server_Card *spell, bool alt, int green)
    {
        setPool(player, "g", green);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        ResponseContainer rc(0);
        GameEventStorage ges;
        player->cmdPayCost(cmd, rc, ges);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? *response : Response_PayCost();
    }

    /// Moves @p card from the stack to its controller's battlefield; returns what is left to be done by hand.
    QStringList enter(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                reasons << QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return reasons;
    }

    void resolveCard(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        EXPECT_EQ(send(player, command), Response::RespOk);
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

    void resolveOnlyOffer(Server_Player *player)
    {
        const QList<Server_Card *> all = offers(player);
        ASSERT_EQ(all.size(), 1);
        resolveCard(player, all.first());
    }

    /// Casts "Test Blitzer" for its blitz cost (or its mana cost) and resolves everything its entering offers.
    Server_Card *castBlitzer(Server_Player *player, bool blitz)
    {
        Server_Card *card = put(player, "Test Blitzer", ZoneNames::STACK);
        if (!card) {
            return nullptr;
        }
        EXPECT_TRUE(pay(player, card, blitz, blitz ? 2 : 5).paid());
        EXPECT_TRUE(enter(player, card).isEmpty()) << "the server saw what was paid: nothing is left to the player";
        EXPECT_EQ(offers(player).size(), blitz ? 1 : 0);
        for (Server_Card *offer : offers(player)) {
            resolveCard(player, offer);
        }
        return card;
    }

    /// @p player resolves @p spell aimed at @p target.
    void castAt(Server_Player *player, const QString &spell, const Server_Card *target)
    {
        Server_Card *card = put(player, spell, ZoneNames::STACK);
        ASSERT_NE(card, nullptr);
        GameCommand command;
        auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
        arrow->set_start_player_id(player->getPlayerId());
        arrow->set_start_zone(ZoneNames::STACK);
        arrow->set_start_card_id(card->getId());
        arrow->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow->set_target_zone(target->getZone()->getName().toStdString());
        arrow->set_target_card_id(target->getId());
        ASSERT_EQ(send(player, command), Response::RespOk);
        resolveCard(player, card);
    }

    /// Player 0 attacks player 1 with @p attacker, which @p blocker blocks, and combat damage is dealt.
    void fight(const Server_Card *attacker, const Server_Card *blocker)
    {
        game->setActivePhase(5);
        GameCommand declare;
        auto *attack = declare.MutableExtension(Command_DeclareAttacker::ext);
        attack->set_card_id(attacker->getId());
        attack->set_defender_player_id(players[1]->getPlayerId());
        ASSERT_EQ(send(players[0], declare), Response::RespOk);
        GameCommand attackers;
        attackers.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(send(players[0], attackers), Response::RespOk);
        game->setActivePhase(6);
        GameCommand block;
        auto *declared = block.MutableExtension(Command_DeclareBlocker::ext);
        declared->set_card_id(blocker->getId());
        declared->set_attacker_player_id(players[0]->getPlayerId());
        declared->set_attacker_card_id(attacker->getId());
        ASSERT_EQ(send(players[1], block), Response::RespOk);
        GameCommand blockers;
        blockers.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(send(players[1], blockers), Response::RespOk);
        game->setActivePhase(7);
        GameCommand damage;
        damage.MutableExtension(Command_DealCombatDamage::ext);
        ASSERT_EQ(send(players[0], damage), Response::RespOk);
    }

    static bool in(Server_Player *player, const char *name, const Server_Card *card)
    {
        return zone(player, name)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static Server_Card *tokenOn(Server_Player *player, const char *name)
    {
        for (Server_Card *card : zone(player, name)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Player 1 takes control of @p card.
    void steal(Server_Card *card)
    {
        castAt(players[1], "Test Steal", card);
        ASSERT_TRUE(in(players[1], ZoneNames::TABLE, card));
        for (auto *ui : uis) {
            ui->seen.clear();
        }
    }

    /// A token copy of player 0's "Test Omen" that player 1 has taken control of. The Omen itself is put away.
    Server_Card *stolenToken()
    {
        Server_Card *omen = put(players[0], "Test Omen");
        if (!omen) {
            return nullptr;
        }
        castAt(players[0], "Test Twin", omen);
        Server_Card *token = tokenOn(players[0], ZoneNames::TABLE);
        move(players[0], omen, ZoneNames::TABLE, ZoneNames::EXILE);
        if (token) {
            steal(token);
        }
        return token;
    }

    /// Every client was told once that a card was destroyed: @p cardId on @p holder's battlefield.
    void expectDestroyed(const Server_Player *holder, int cardId)
    {
        for (const auto *ui : uis) {
            int count = 0;
            for (const GameEvent &event : ui->seen) {
                if (!event.HasExtension(Event_DestroyCard::ext) ||
                    event.GetExtension(Event_DestroyCard::ext).ability_token()) {
                    continue;
                }
                ++count;
                EXPECT_EQ(event.player_id(), holder->getPlayerId());
                EXPECT_EQ(int(event.GetExtension(Event_DestroyCard::ext).card_id()), cardId);
                EXPECT_EQ(event.GetExtension(Event_DestroyCard::ext).zone_name(), ZoneNames::TABLE);
            }
            EXPECT_EQ(count, 1);
        }
    }

    /// @p player sacrifices @p card to "Test Altar" for mana.
    void sacrificeForMana(Server_Player *player, const Server_Card *card)
    {
        const Server_Card *altar = put(player, "Test Altar");
        ASSERT_NE(altar, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(altar->getId());
        cmd->set_sacrifice_card_id(card->getId());
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// @p player sacrifices @p card as the alternative cost of "Test Offering".
    void sacrificeForSpell(Server_Player *player, const Server_Card *card)
    {
        const Server_Card *spell = put(player, "Test Offering", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        EXPECT_FALSE(pay(player, spell, true, 0).paid()) << "it asks what to sacrifice first";
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        ASSERT_EQ(prompt->spec.options.size(), 1);
        ASSERT_EQ(prompt->spec.options.first().cardId, card->getId());
        GameCommand command;
        auto *answer = command.MutableExtension(Command_PromptResponse::ext);
        answer->set_prompt_id(prompt->promptId);
        answer->add_option(0);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

TEST_F(BlitzTest, SacrificedAtTheEndStepItDrawsACard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    const int hand = handSize(p);
    game->setActivePhase(kEndStep);
    resolveOnlyOffer(p);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, card)) << "sacrificed";
    EXPECT_EQ(handSize(p), hand);
    resolveOnlyOffer(p);
    EXPECT_EQ(handSize(p), hand + 1);
}

TEST_F(BlitzTest, CastNormallyItStaysAndDrawsNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castBlitzer(p, false);
    ASSERT_NE(card, nullptr);
    game->setActivePhase(kEndStep);
    EXPECT_TRUE(offers(p).isEmpty());
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    castAt(players[1], "Test Kill", card);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, card));
    EXPECT_TRUE(offers(p).isEmpty()) << "no empty trigger for a creature that wasn't blitzed";
}

TEST_F(BlitzTest, DestroyedItDrawsACardAndTheEndStepDoesNothingMore)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    const int hand = handSize(p);
    castAt(players[1], "Test Kill", card);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, card));
    resolveOnlyOffer(p);
    EXPECT_EQ(handSize(p), hand + 1);
    game->setActivePhase(kEndStep);
    resolveOnlyOffer(p);
    EXPECT_TRUE(in(p, ZoneNames::GRAVE, card));
    EXPECT_EQ(handSize(p), hand + 1);
}

TEST_F(BlitzTest, MovedToTheGraveyardByHandItDrawsACard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    const int hand = handSize(p);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    ASSERT_EQ(send(p, command), Response::RespOk);
    resolveOnlyOffer(p);
    EXPECT_EQ(handSize(p), hand + 1);
}

TEST_F(BlitzTest, KilledByDamageItDrawsACard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    const int hand = handSize(p);
    castAt(players[1], "Test Bolt", card);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, card));
    resolveOnlyOffer(p);
    EXPECT_EQ(handSize(p), hand + 1);
}

TEST_F(BlitzTest, KilledInCombatItDrawsACard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ogre = put(players[1], "Test Ogre");
    ASSERT_NE(ogre, nullptr);
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    const int hand = handSize(p);
    fight(card, ogre);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, card));
    resolveOnlyOffer(p);
    EXPECT_EQ(handSize(p), hand + 1);
}

TEST_F(BlitzTest, ExiledItDrawsNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    castAt(players[1], "Test Exile", card);
    ASSERT_TRUE(in(p, ZoneNames::EXILE, card));
    EXPECT_TRUE(offers(p).isEmpty());
}

TEST_F(BlitzTest, ItsControllerAsItDiedDrawsTheCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    castAt(thief, "Test Steal", card);
    ASSERT_TRUE(in(thief, ZoneNames::TABLE, card));
    const int hand = handSize(p);
    game->setActivePhase(kEndStep);
    resolveOnlyOffer(p);
    EXPECT_TRUE(in(thief, ZoneNames::TABLE, card)) << "a player can't sacrifice what they don't control";
    const int thiefHand = handSize(thief);
    castAt(p, "Test Kill", card);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, card));
    EXPECT_TRUE(offers(p).isEmpty());
    resolveOnlyOffer(thief);
    EXPECT_EQ(handSize(thief), thiefHand + 1);
    EXPECT_EQ(handSize(p), hand);
}

TEST_F(BlitzTest, StolenAndKilledInCombatItsLastControllerDraws)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *ogre = put(p, "Test Ogre");
    ASSERT_NE(ogre, nullptr);
    ogre->setSummoningSick(false);
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    castAt(thief, "Test Steal", card);
    ASSERT_TRUE(in(thief, ZoneNames::TABLE, card));
    fight(ogre, card);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, card));
    EXPECT_TRUE(offers(p).isEmpty());
    EXPECT_EQ(offers(thief).size(), 1);
}

TEST_F(BlitzTest, StolenAndSacrificedItsLastControllerDraws)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    castAt(thief, "Test Steal", card);
    Server_Card *purge = put(p, "Test Purge", ZoneNames::STACK);
    ASSERT_NE(purge, nullptr);
    resolveCard(p, purge);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, card));
    EXPECT_TRUE(offers(p).isEmpty());
    EXPECT_EQ(offers(thief).size(), 1);
}

// The same for a printed dies trigger.
TEST_F(BlitzTest, AStolenCreaturesDiesTriggerIsItsLastControllers)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *omen = put(p, "Test Omen");
    ASSERT_NE(omen, nullptr);
    castAt(thief, "Test Steal", omen);
    ASSERT_TRUE(in(thief, ZoneNames::TABLE, omen));
    castAt(p, "Test Kill", omen);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, omen));
    EXPECT_TRUE(offers(p).isEmpty());
    EXPECT_EQ(offers(thief).size(), 1);
}

TEST_F(BlitzTest, AStolenCreatureLeavesForItsOwnersZone)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    const QList<QPair<QString, const char *>> ways = {
        {"Test Bounce", ZoneNames::HAND}, {"Test Tuck", ZoneNames::DECK}, {"Test Exile", ZoneNames::EXILE}};
    for (const auto &[spell, to] : ways) {
        Server_Card *omen = put(p, "Test Omen");
        ASSERT_NE(omen, nullptr);
        castAt(thief, "Test Steal", omen);
        ASSERT_TRUE(in(thief, ZoneNames::TABLE, omen));
        castAt(p, spell, omen);
        EXPECT_TRUE(in(p, to, omen)) << to;
        EXPECT_TRUE(offers(p).isEmpty()) << to;
        EXPECT_TRUE(offers(thief).isEmpty()) << to;
        // The spell is cast again for the next way out.
        for (Server_Card *used : zone(thief, ZoneNames::GRAVE)->getCards()) {
            move(thief, used, ZoneNames::GRAVE, ZoneNames::HAND);
        }
    }
}

TEST_F(BlitzTest, BlinkedItIsANewCreatureThatStays)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::TABLE, ZoneNames::EXILE);
    move(p, card, ZoneNames::EXILE, ZoneNames::TABLE);
    game->setActivePhase(kEndStep);
    resolveOnlyOffer(p);
    EXPECT_TRUE(in(p, ZoneNames::TABLE, card));
}

// The clients look a destroyed card up on the battlefield of the player the event names, so it must be the player who
// had it, whichever way it leaves.
class StolenTokenTest : public BlitzTest, public ::testing::WithParamInterface<const char *>
{
};

TEST_P(StolenTokenTest, ItsRemovalIsSentForThePlayerWhoHadIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *token = stolenToken();
    ASSERT_NE(token, nullptr);
    const int id = token->getId();
    const QString way = GetParam();
    if (way == "mana") {
        sacrificeForMana(thief, token);
    } else if (way == "spell") {
        sacrificeForSpell(thief, token);
    } else if (way == "Test Purge" || way == "Test Wash") {
        Server_Card *spell = put(p, way, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        resolveCard(p, spell);
    } else {
        castAt(p, way, token);
        if (way == "Test Doom") {
            ASSERT_TRUE(in(thief, ZoneNames::TABLE, token));
            game->setActivePhase(kEndStep);
        }
    }
    EXPECT_EQ(tokenOn(thief, ZoneNames::TABLE), nullptr);
    EXPECT_EQ(tokenOn(p, ZoneNames::TABLE), nullptr);
    expectDestroyed(thief, id);
}

INSTANTIATE_TEST_SUITE_P(Ways,
                         StolenTokenTest,
                         ::testing::Values("Test Kill",   // destroyed by a spell
                                           "Test Bolt",   // damage, by state-based actions
                                           "Test Purge",  // sacrificed by a spell
                                           "Test Bounce", // to its owner's hand
                                           "Test Tuck",   // to its owner's library
                                           "Test Exile",
                                           "Test Wash", // every creature to its owner's hand
                                           "Test Doom", // destroyed by an end step duty
                                           "mana",      // sacrificed for a mana ability
                                           "spell"));   // sacrificed for an alternative cost

TEST_F(BlitzTest, ACardUnderAStolenTokenComesBackWhereTheTokenWas)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *omen = put(p, "Test Omen");
    ASSERT_NE(omen, nullptr);
    GameCommand command;
    auto *create = command.MutableExtension(Command_CreateToken::ext);
    create->set_zone(ZoneNames::TABLE);
    create->set_card_name("Test Bear");
    create->set_pt("2/2");
    create->set_destroy_on_zone_change(true);
    create->set_target_zone(ZoneNames::TABLE);
    create->set_target_card_id(omen->getId());
    create->set_target_mode(Command_CreateToken::TRANSFORM_INTO);
    ASSERT_EQ(send(p, command), Response::RespOk);
    Server_Card *token = tokenOn(p, ZoneNames::TABLE);
    ASSERT_NE(token, nullptr);
    steal(token);
    const int id = token->getId();
    castAt(p, "Test Kill", token);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, omen));
    expectDestroyed(thief, id);
    // The next id of the player whose battlefield it is on, then the move away under that id.
    const int next = thief->newCardId() - 1;
    for (const auto *ui : uis) {
        int created = 0;
        int moved = 0;
        for (const GameEvent &event : ui->seen) {
            if (event.HasExtension(Event_CreateToken::ext) &&
                event.GetExtension(Event_CreateToken::ext).card_name() == "Test Omen") {
                ++created;
                EXPECT_EQ(event.player_id(), thief->getPlayerId());
                EXPECT_EQ(int(event.GetExtension(Event_CreateToken::ext).card_id()), next);
            }
            if (event.HasExtension(Event_MoveCard::ext) &&
                event.GetExtension(Event_MoveCard::ext).card_name() == "Test Omen") {
                ++moved;
                const Event_MoveCard &move = event.GetExtension(Event_MoveCard::ext);
                EXPECT_EQ(move.start_player_id(), thief->getPlayerId());
                EXPECT_EQ(int(move.card_id()), next);
                EXPECT_EQ(move.target_player_id(), p->getPlayerId());
                EXPECT_EQ(int(move.new_card_id()), omen->getId());
            }
        }
        EXPECT_EQ(created, 1);
        EXPECT_EQ(moved, 1);
    }
}

TEST_F(BlitzTest, AStolenCreatureDestroyedAtTheEndStepIsItsLastControllers)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *omen = put(p, "Test Omen");
    ASSERT_NE(omen, nullptr);
    steal(omen);
    castAt(p, "Test Doom", omen);
    ASSERT_TRUE(in(thief, ZoneNames::TABLE, omen));
    game->setActivePhase(kEndStep);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, omen));
    EXPECT_TRUE(offers(p).isEmpty());
    EXPECT_EQ(offers(thief).size(), 1);
}

TEST_F(BlitzTest, AStolenCreatureSacrificedForManaIsItsLastControllers)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *omen = put(p, "Test Omen");
    ASSERT_NE(omen, nullptr);
    steal(omen);
    sacrificeForMana(thief, omen);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, omen));
    EXPECT_TRUE(offers(p).isEmpty());
    EXPECT_EQ(offers(thief).size(), 1);
}

TEST_F(BlitzTest, AStolenCreatureSacrificedForASpellIsItsLastControllers)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *omen = put(p, "Test Omen");
    ASSERT_NE(omen, nullptr);
    steal(omen);
    sacrificeForSpell(thief, omen);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, omen));
    EXPECT_TRUE(offers(p).isEmpty());
    EXPECT_EQ(offers(thief).size(), 1);
}

TEST_F(BlitzTest, AStolenCardPutOnALibraryIsRevealedFromItsOwners)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *omen = put(p, "Test Omen");
    ASSERT_NE(omen, nullptr);
    steal(omen);
    zone(p, ZoneNames::DECK)->setAlwaysRevealTopCard(true);
    CardToMove top;
    top.set_card_id(omen->getId());
    GameEventStorage ges;
    ASSERT_EQ(thief->moveCard(ges, zone(thief, ZoneNames::TABLE), {&top}, zone(thief, ZoneNames::DECK), 0, 0),
              Response::RespOk);
    ASSERT_TRUE(in(p, ZoneNames::DECK, omen));
    int revealed = 0;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_RevealCards::ext)) {
            ++revealed;
            EXPECT_EQ(item->getGameEvent().player_id(), p->getPlayerId());
        }
    }
    EXPECT_EQ(revealed, 1);
}

TEST_F(BlitzTest, AStolenCardPutOnALibraryIsLookedAtByItsOwnerOnly)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *thief = players[1];
    Server_Card *omen = put(p, "Test Omen");
    ASSERT_NE(omen, nullptr);
    steal(omen);
    zone(p, ZoneNames::DECK)->setAlwaysLookAtTopCard(true);
    CardToMove top;
    top.set_card_id(omen->getId());
    GameEventStorage ges;
    ASSERT_EQ(thief->moveCard(ges, zone(thief, ZoneNames::TABLE), {&top}, zone(thief, ZoneNames::DECK), 0, 0),
              Response::RespOk);
    ges.sendToGame(game);
    ASSERT_TRUE(in(p, ZoneNames::DECK, omen));
    for (int i = 0; i < 2; ++i) {
        int revealed = 0;
        for (const GameEvent &event : uis[i]->seen) {
            if (event.HasExtension(Event_RevealCards::ext)) {
                ++revealed;
                EXPECT_EQ(event.player_id(), p->getPlayerId());
            }
        }
        EXPECT_EQ(revealed, i == 0 ? 1 : 0) << "player " << i;
    }
}

TEST_F(BlitzTest, ATokenCopyOfTheCreatureWasNotBlitzed)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    castAt(p, "Test Twin", card);
    Server_Card *token = tokenOn(p, ZoneNames::TABLE);
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(offers(p).isEmpty());
    castAt(players[1], "Test Kill", token);
    ASSERT_EQ(tokenOn(p, ZoneNames::TABLE), nullptr);
    EXPECT_TRUE(offers(p).isEmpty()) << "no blitz cost was paid for the token";
}

TEST_F(BlitzTest, ACopyOfTheSpellWasBlitzedToo)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Blitzer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_TRUE(pay(p, spell, true, 2).paid());
    castAt(p, "Test Echo", spell);
    Server_Card *copy = tokenOn(p, ZoneNames::STACK);
    ASSERT_NE(copy, nullptr);
    resolveCard(p, copy);
    Server_Card *token = tokenOn(p, ZoneNames::TABLE);
    ASSERT_NE(token, nullptr);
    resolveOnlyOffer(p); // haste and the end step sacrifice
    const int hand = handSize(p);
    game->setActivePhase(kEndStep);
    resolveOnlyOffer(p);
    ASSERT_EQ(tokenOn(p, ZoneNames::TABLE), nullptr) << "sacrificed";
    resolveOnlyOffer(p);
    EXPECT_EQ(handSize(p), hand + 1);
}

TEST_F(BlitzTest, UndoingTheSacrificeKeepsItBlitzed)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castBlitzer(p, true);
    ASSERT_NE(card, nullptr);
    game->setActivePhase(kEndStep);
    resolveOnlyOffer(p);
    ASSERT_TRUE(in(p, ZoneNames::GRAVE, card));
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(p, undo), Response::RespOk);
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_TRUE(card->isBlitzed());
}

TEST_F(BlitzTest, ABlitzPaidByHandIsLeftToThePlayer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Blitzer", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    const QStringList notices = enter(p, card);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_TRUE(notices.first().contains("blitz cost")) << notices.first().toStdString();
    EXPECT_TRUE(offers(p).isEmpty());
}

TEST_F(BlitzTest, ABlitzGivenByAnotherCardIsLeftToThePlayer)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Giver"), nullptr);
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::STACK);
    ASSERT_NE(ogre, nullptr);
    const Response_PayCost refused = pay(p, ogre, true, 4);
    EXPECT_FALSE(refused.paid());
    ASSERT_GT(refused.issues_size(), 0);
    EXPECT_NE(refused.issues(0).find("blitz"), std::string::npos) << refused.issues(0);
    const QStringList notices = enter(p, ogre);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_TRUE(notices.first().contains("blitz cost")) << notices.first().toStdString();

    // Mana value 2: not given blitz.
    Server_Card *bear = put(p, "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(enter(p, bear).isEmpty());
}

TEST_F(BlitzTest, ABlitzGivenForGoodInHandIsLeftToThePlayer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::STACK);
    ASSERT_NE(ogre, nullptr);
    // What the perpetual pump of Riveteers Provocateur leaves on the card it chose.
    EndOfTurnBuff buff;
    buff.targetPlayerId = p->getPlayerId();
    buff.targetCardId = EndOfTurnBuff::kOffBattlefield;
    buff.duration = serverrules::Duration::perpetualOn(ogre);
    buff.addKeywords = {"Blitz:CardManaCost:Spell.Creature"};
    game->addEotBuffs({buff});
    const Response_PayCost refused = pay(p, ogre, true, 4);
    EXPECT_FALSE(refused.paid());
    ASSERT_GT(refused.issues_size(), 0);
    EXPECT_NE(refused.issues(0).find("blitz"), std::string::npos) << refused.issues(0);
    const QStringList notices = enter(p, ogre);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_TRUE(notices.first().contains("blitz cost")) << notices.first().toStdString();
}

TEST_F(BlitzTest, ACreatureGivenBlitzButPaidForNormallyGetsNoNotice)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Giver"), nullptr);
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::STACK);
    ASSERT_NE(ogre, nullptr);
    ASSERT_TRUE(pay(p, ogre, false, 4).paid());
    EXPECT_TRUE(enter(p, ogre).isEmpty());
}

} // namespace
