/** @file stable_identity_across_undo_test.cpp
 *  @brief #4244: cards and ability tokens have a stable serial identity across undo; turn history, activations, undo
 *         entries and put-back effects follow it. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <new>

RNG_Abstract *rng = nullptr;

namespace
{

class QuietRng : public RNG_Abstract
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
    {"soldier", "Name:Test Soldier\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"shock", "Name:Test Shock\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"pump", "Name:Test Pump\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +2\n"},
    {"steal", "Name:Test Steal\nManaCost:2 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"make_soldier", "Name:Test Make Soldier\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_2_2_soldier\n"},
    {"make_eot",
     "Name:Test Make Eot\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_2_2_soldier | AtEOT$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString text = QString::fromLatin1(script[1]);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(text.section(QLatin1Char('\n'), 0, 0).mid(5), "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StableIdentityUndoTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addTokenScript(
            "w_2_2_soldier", "Name:Soldier Token\nManaCost:no cost\nTypes:Creature Soldier\nPT:2/2\nColors:white\n");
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
        game->setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zoneName)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *to = zone(player, zoneName);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode
    castAt(Server_Player *caster, const char *name, const Server_Card *target, Server_Card **spellOut = nullptr)
    {
        Server_Card *spell = put(caster, QString::fromLatin1(name), ZoneNames::STACK);
        if (!spell) {
            return Response::RespNameNotFound;
        }
        GameEventStorage arrowGes;
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, arrowGes), Response::RespOk);
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        const Response::ResponseCode result = send(caster, command);
        if (spellOut) {
            *spellOut = spell;
        }
        return result;
    }

    Response::ResponseCode resolveCard(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Server_Card *makeToken(Server_Player *player, int x = 0, int y = 0)
    {
        const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
        GameCommand command;
        auto *token = command.MutableExtension(Command_CreateToken::ext);
        token->set_zone(ZoneNames::TABLE);
        token->set_card_name("Soldier Token");
        token->set_token_script("w_2_2_soldier");
        token->set_pt("2/2");
        token->set_destroy_on_zone_change(true);
        token->set_x(x);
        token->set_y(y);
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        ADD_FAILURE() << "no token";
        return nullptr;
    }

    Server_Card *castMakeToken(Server_Player *player, const char *spellName)
    {
        Server_Card *spell = put(player, QString::fromLatin1(spellName), ZoneNames::STACK);
        EXPECT_EQ(resolveCard(player, spell), Response::RespOk);
        Server_CardZone *table = zone(player, ZoneNames::TABLE);
        for (Server_Card *card : table->getCards()) {
            if (card->getTokenScript() == QLatin1String("w_2_2_soldier")) {
                return card;
            }
        }
        return nullptr;
    }

    bool dealtDamageThisTurn(const Server_Card *card) const
    {
        return game->getTurnHistory()->damageDoneBy.value({card->getSerial(), card->getZoneChanges()}, 0) > 0;
    }

    bool attackedThisTurn(const Server_Card *card, int defenderId) const
    {
        return game->getTurnHistory()
            ->attackedPlayersBySource.value({card->getSerial(), card->getZoneChanges()})
            .contains(defenderId);
    }
};

} // namespace

// #3636: a token that comes back through undo still attacked this turn, and did not attack twice.
TEST_F(StableIdentityUndoTest, TokenStillAttackedOnceAfterKillUndo)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    const quintptr serial = token->getSerial();

    GameCommand phase;
    phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(5); // declare attackers
    ASSERT_EQ(send(players[0], phase), Response::RespOk);
    GameCommand attack;
    auto *declare = attack.MutableExtension(Command_DeclareAttacker::ext);
    declare->set_card_id(token->getId());
    declare->set_defender_player_id(players[1]->getPlayerId());
    ASSERT_EQ(send(players[0], attack), Response::RespOk);
    GameCommand confirm;
    confirm.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(send(players[0], confirm), Response::RespOk);
    EXPECT_TRUE(attackedThisTurn(token, players[1]->getPlayerId()));
    ASSERT_EQ(game->getTurnHistory()->attackers.size(), 1);

    ASSERT_EQ(castAt(players[1], "Test Doom", token), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *back = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(back->getSerial(), serial) << "the token made again takes over the old object's identity";
    EXPECT_TRUE(attackedThisTurn(back, players[1]->getPlayerId()));
    EXPECT_EQ(game->getTurnHistory()->attackers.size(), 1);
}

// #3868: a new token at a reused address has not dealt damage this turn.
TEST_F(StableIdentityUndoTest, NewTokenAtReusedAddressHasNotDealtDamage)
{
    startGame();
    Server_Card *first = makeToken(players[0]);
    ASSERT_NE(first, nullptr);
    const quintptr firstSerial = first->getSerial();
    GameCommand phase;
    phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(5);
    ASSERT_EQ(send(players[0], phase), Response::RespOk);
    GameCommand attack;
    auto *declare = attack.MutableExtension(Command_DeclareAttacker::ext);
    declare->set_card_id(first->getId());
    declare->set_defender_player_id(players[1]->getPlayerId());
    ASSERT_EQ(send(players[0], attack), Response::RespOk);
    GameCommand confirm;
    confirm.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(send(players[0], confirm), Response::RespOk);
    GameCommand blockers;
    blockers.MutableExtension(Command_SetActivePhase::ext)->set_phase(6);
    ASSERT_EQ(send(players[0], blockers), Response::RespOk);
    GameCommand confirmBlockers;
    confirmBlockers.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(send(players[1], confirmBlockers), Response::RespOk);
    GameCommand deal;
    deal.MutableExtension(Command_DealCombatDamage::ext)->set_preview(false);
    ASSERT_EQ(send(players[0], deal), Response::RespOk);
    EXPECT_TRUE(dealtDamageThisTurn(first));
    ASSERT_EQ(castAt(players[1], "Test Doom", first), Response::RespOk);
    Server_Card *second = makeToken(players[0]);
    ASSERT_NE(second, nullptr);
    EXPECT_NE(second->getSerial(), firstSerial);
    EXPECT_FALSE(dealtDamageThisTurn(second));
}

// #3858: declining a trigger whose offer reuses the address of an earlier ability token keeps the activation.
TEST_F(StableIdentityUndoTest, DecliningTriggerOfferAtReusedAddressKeepsActivation)
{
    startGame();
    Server_Card *source = put(players[0], "Test Soldier", ZoneNames::TABLE);
    ASSERT_NE(source, nullptr);

    alignas(Server_Card) unsigned char storage[sizeof(Server_Card)];
    auto *token = new (storage) Server_Card({QStringLiteral("Test Soldier"), QString()}, 100, 0, 0);
    const quintptr serial = token->getSerial();
    const quintptr address = reinterpret_cast<quintptr>(token);
    noteAbilityActivated(players[0], server.library, source, token, {QStringLiteral("Equip")});
    ASSERT_EQ(game->getTurnHistory()->activations.size(), 1);
    ASSERT_EQ(game->getTurnHistory()->activations.first().token, serial);
    token->~Server_Card();

    // A trigger offer allocated at the freed address: the same pointer, a new object and serial.
    auto *offer = new (storage) Server_Card({QStringLiteral("Test Soldier"), QString()}, 101, 0, 0);
    ASSERT_EQ(reinterpret_cast<quintptr>(offer), address);
    ASSERT_NE(offer->getSerial(), serial);
    offer->setOfferedTrigger(0, source);
    game->forgetActivation(offer); // as processMoveCard does when the offer is declined

    ASSERT_EQ(game->getTurnHistory()->activations.size(), 1)
        << "the activation of the old object is not dropped by the new offer";
    EXPECT_EQ(game->getTurnHistory()->activations.first().token, serial);
    offer->~Server_Card();
}

// #3685 case 1: a token given to another player, destroyed there, made again by undo; undoing the giving brings it
// back.
TEST_F(StableIdentityUndoTest, TokenGivenDestroyedAndMadeAgainCanBeGivenBack)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    const quintptr serial = token->getSerial();
    const int oldId = token->getId();

    GameCommand give;
    auto *move = give.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(players[0]->getPlayerId());
    move->set_start_zone(ZoneNames::TABLE);
    move->set_target_player_id(players[1]->getPlayerId());
    move->set_target_zone(ZoneNames::TABLE);
    move->set_x(0);
    move->set_y(0);
    move->mutable_cards_to_move()->add_card()->set_card_id(oldId);
    ASSERT_EQ(send(players[0], give), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *onB = zone(players[1], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(onB->getSerial(), serial);

    ASSERT_EQ(castAt(players[0], "Test Doom", onB), Response::RespOk);
    ASSERT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(undo(players[0]), Response::RespOk) << "undo the destruction";
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *back = zone(players[1], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(back->getSerial(), serial);

    const Response::ResponseCode gaveBack = undo(players[0]);
    ASSERT_EQ(gaveBack, Response::RespOk) << "undo the giving";
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().first()->getSerial(), serial);
}

// #3685 case 2: a stolen token destroyed, both theft and destruction undone; the object is followed by serial.
TEST_F(StableIdentityUndoTest, StolenTokenDestroyedAndBothUndoneFollowsTheObject)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    const quintptr serial = token->getSerial();
    ASSERT_EQ(castAt(players[1], "Test Steal", token), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *stolen = zone(players[1], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(stolen->getSerial(), serial);

    ASSERT_EQ(castAt(players[0], "Test Doom", stolen), Response::RespOk);
    ASSERT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(undo(players[0]), Response::RespOk) << "undo the destruction";
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first()->getSerial(), serial);
    const Response::ResponseCode undoTheft = undo(players[1]);
    ASSERT_EQ(undoTheft, Response::RespOk) << "undo the theft";
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().first()->getSerial(), serial);
}

// #3685 case 2 with its old id taken: the token comes back under a new id, and the older theft entry still finds it.
TEST_F(StableIdentityUndoTest, StolenTokenWithOldIdTakenComesBackUnderANewOne)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    const quintptr serial = token->getSerial();
    ASSERT_EQ(castAt(players[1], "Test Steal", token), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *stolen = zone(players[1], ZoneNames::TABLE)->getCards().first();
    const int stolenId = stolen->getId();
    ASSERT_EQ(castAt(players[0], "Test Doom", stolen), Response::RespOk);
    ASSERT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().isEmpty());

    GameEventStorage fillerGes;
    players[1]->setNextTokenId(stolenId);
    Server_Card *filler = players[1]->createTokenCard(zone(players[1], ZoneNames::TABLE),
                                                      TokenCardRef("Soldier Token", QString(), "w_2_2_soldier"), 0, 0,
                                                      QString(), true, fillerGes);
    ASSERT_NE(filler, nullptr);
    ASSERT_EQ(filler->getId(), stolenId) << "the old id is taken before the undo";

    ASSERT_EQ(undo(players[0]), Response::RespOk) << "undo the destruction";
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
    Server_Card *back = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        if (card != filler) {
            back = card;
        }
    }
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(back->getSerial(), serial);
    EXPECT_NE(back->getId(), stolenId) << "the new object gets a new id because its old one was taken";

    ASSERT_EQ(undo(players[1]), Response::RespOk) << "undo the theft";
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().first()->getSerial(), serial);
}

// #3685 case 3: an entry that changed a token gone and not made again is refused, not reported done.
TEST_F(StableIdentityUndoTest, UndoingAChangeToAGoneTokenIsRefused)
{
    startGame();
    Server_Card *token = makeToken(players[0]);
    ASSERT_NE(token, nullptr);
    GameCommand tap;
    auto *attr = tap.MutableExtension(Command_SetCardAttr::ext);
    attr->set_zone(ZoneNames::TABLE);
    attr->set_card_id(token->getId());
    attr->set_attribute(AttrTapped);
    attr->set_attr_value("1");
    ASSERT_EQ(send(players[0], tap), Response::RespOk);
    ASSERT_TRUE(token->getTapped());

    // Destroy it outside any undoable command, so it is gone and not made again.
    {
        CardToMove move;
        move.set_card_id(token->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    ASSERT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_NE(undo(players[0]), Response::RespOk);
}

// #3696: a token dies as the turn changes; undoing the death and then the phase change keeps its duty and pump.
TEST_F(StableIdentityUndoTest, DutyAndPumpStayAfterBothUndos)
{
    startGame();
    Server_Card *token = castMakeToken(players[0], "Test Make Eot");
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    ASSERT_EQ(castAt(players[0], "Test Pump", token), Response::RespOk);
    EXPECT_EQ(token->getPT(), "4/4");
    const quintptr serial = token->getSerial();

    // A phase change records the token with its duty and pump.
    GameCommand phase;
    phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(4);
    ASSERT_EQ(send(players[0], phase), Response::RespOk);

    // The token dies; undo the death, then the phase change.
    ASSERT_EQ(castAt(players[1], "Test Doom", token), Response::RespOk);
    ASSERT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(undo(players[1]), Response::RespOk) << "undo the death";
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *back = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(back->getSerial(), serial);
    EXPECT_EQ(back->getPT(), "4/4");
    EXPECT_EQ(game->getEndStepDuties().size(), 1);

    ASSERT_EQ(undo(players[0]), Response::RespOk) << "undo the phase change";
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *again = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(again->getSerial(), serial);
    EXPECT_EQ(game->getEndStepDuties().size(), 1) << "the duty is still on the returned token";
    EXPECT_EQ(again->getPT(), "4/4") << "the pump is still on the returned token";

    // And the duty still comes due.
    GameCommand endStep;
    endStep.MutableExtension(Command_SetActivePhase::ext)->set_phase(10);
    ASSERT_EQ(send(players[0], endStep), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}
