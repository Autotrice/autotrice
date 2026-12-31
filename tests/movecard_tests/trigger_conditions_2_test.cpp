/** @file trigger_conditions_2_test.cpp
 *  @brief Mode$ AbilityCast (ValidSA$, ValidCard$), Mode$ CounterAdded ValidSource$ and a presence gate over both the
 *         battlefield and the graveyard, with three players. Named cards carry their Forge scripts, "Test" cards are
 *         made up.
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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
    {"copier", "Name:Test Copier\nManaCost:1\nTypes:Artifact\n"
               "T:Mode$ AbilityCast | ValidCard$ Creature.inZoneBattlefield | ValidSA$ SpellAbility.!ManaAbility | "
               "ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigCopy\n"
               "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n"},
    {"crackdown_construct",
     "Name:Test Creature Alpha\n"
     "ManaCost:4\n"
     "Types:Artifact Creature Construct\n"
     "PT:2/2\n"
     "T:Mode$ AbilityCast | ValidCard$ Artifact.inZoneBattlefield,Creature.inZoneBattlefield | ValidSA$ "
     "SpellAbility.!ManaAbility | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPump\n"
     "SVar:TrigPump:DB$ Pump | Defined$ Self | NumAtt$ +1 | NumDef$ +1\n"},
    {"runic_armasaur", "Name:Test Creature Bravo\n"
                       "ManaCost:1 G G\n"
                       "Types:Creature Dinosaur\n"
                       "PT:2/5\n"
                       "T:Mode$ AbilityCast | ValidActivatingPlayer$ Opponent | ValidCard$ "
                       "Creature.inZoneBattlefield,Land.inZoneBattlefield | ValidSA$ SpellAbility.!ManaAbility | "
                       "TriggerZones$ Battlefield | OptionalDecider$ You | Execute$ TrigDraw\n"
                       "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"frenzied_raider", "Name:Test Creature Charlie\n"
                        "ManaCost:1 R\n"
                        "Types:Creature Demon Berserker\n"
                        "PT:2/2\n"
                        "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated.Boast | TriggerZones$ "
                        "Battlefield | Execute$ TrigPutCounter\n"
                        "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"keral_keep_disciples", "Name:Test Creature Delta\n"
                             "ManaCost:2 R R\n"
                             "Types:Creature Human Monk\n"
                             "PT:4/3\n"
                             "T:Mode$ AbilityCast | ValidCard$ Planeswalker.Chandra | ValidActivatingPlayer$ You | "
                             "ValidSA$ Activated.Loyalty | TriggerZones$ Battlefield | Execute$ TrigDealDamage\n"
                             "SVar:TrigDealDamage:DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ 1\n"},
    {"marvel_boy_noh_varr", "Name:Test Creature Echo\n"
                            "ManaCost:1 RW\n"
                            "Types:Legendary Creature Kree Soldier Hero\n"
                            "PT:1/1\n"
                            "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ "
                            "Creature.Other+YouCtrl | TriggerZones$ Battlefield | Execute$ TrigPutCounter\n"
                            "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated.PowerUp | "
                            "TriggerZones$ Battlefield | Execute$ TrigPutCounter | Secondary$ True\n"
                            "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"
                            "SVar:BuffedBy:Creature\n"},
    {"knight_of_wundagore", "Name:Test Creature Foxtrot\n"
                            "ManaCost:1 G\n"
                            "Types:Creature Cat Knight Villain\n"
                            "PT:2/1\n"
                            "K:Trample\n"
                            "T:Mode$ CounterAdded | ValidCard$ Creature.Other | ValidSource$ You | CounterType$ P1P1 | "
                            "TriggerZones$ Battlefield | Execute$ TrigPutCounter | ActivationLimit$ 1\n"
                            "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"mikey_leo_chaos_order", "Name:Test Creature Golf\n"
                              "ManaCost:GW GW\n"
                              "Types:Legendary Creature Mutant Ninja Turtle\n"
                              "PT:2/2\n"
                              "T:Mode$ CounterAdded | ValidCard$ Creature.YouCtrl | ValidSource$ You | TriggerZones$ "
                              "Battlefield | Execute$ TrigDraw | ActivationLimit$ 1\n"
                              "SVar:TrigDraw:DB$ Draw\n"},
    {"cleric", "Name:Test Cleric\n"
               "ManaCost:1\n"
               "Types:Creature Test\n"
               "PT:1/1\n"
               "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1\n"},
    {"martyr", "Name:Test Martyr\n"
               "ManaCost:1\n"
               "Types:Creature Test\n"
               "PT:1/1\n"
               "A:AB$ GainLife | Cost$ Sac<1/CARDNAME> | LifeAmount$ 1\n"},
    {"shrine", "Name:Test Shrine\n"
               "ManaCost:1\n"
               "Types:Enchantment\n"
               "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1\n"},
    {"ghost", "Name:Test Ghost\n"
              "ManaCost:1\n"
              "Types:Creature Test\n"
              "PT:1/1\n"
              "A:AB$ GainLife | Cost$ 0 | ActivationZone$ Graveyard | LifeAmount$ 1\n"},
    {"boaster", "Name:Test Boaster\n"
                "ManaCost:1\n"
                "Types:Creature Test\n"
                "PT:1/1\n"
                "A:AB$ GainLife | Cost$ 0 | Boast$ True | LifeAmount$ 1\n"},
    {"power", "Name:Test Power\n"
              "ManaCost:1\n"
              "Types:Creature Test\n"
              "PT:1/1\n"
              "A:AB$ GainLife | Cost$ 0 | PowerUp$ True | LifeAmount$ 1\n"},
    {"chandra", "Name:Test Chandra\n"
                "ManaCost:1\n"
                "Types:Legendary Planeswalker Chandra\n"
                "Loyalty:3\n"
                "A:AB$ GainLife | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | LifeAmount$ 1\n"},
    {"jace", "Name:Test Jace\n"
             "ManaCost:1\n"
             "Types:Legendary Planeswalker Jace\n"
             "Loyalty:3\n"
             "A:AB$ GainLife | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | LifeAmount$ 1\n"},
    {"grower", "Name:Test Grower\n"
               "ManaCost:1\n"
               "Types:Creature Test\n"
               "PT:1/1\n"
               "A:AB$ PutCounter | Cost$ 0 | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"hold", "Name:Test Hold\n"
             "ManaCost:1\n"
             "Types:Enchantment\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | PresentZone$ "
             "Battlefield,Graveyard | IsPresent$ Desert | PresentPlayer$ You | Execute$ TrigGainLife\n"
             "SVar:TrigGainLife:DB$ GainLife | LifeAmount$ 3\n"},
    {"dune", "Name:Test Dune\n"
             "Types:Land Desert\n"},
    {"forest", "Name:Forest\n"
               "Types:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Creature Alpha", "Test Copier", "Test Creature Bravo", "Test Creature Charlie",
                             "Test Creature Delta", "Test Creature Echo", "Test Creature Foxtrot", "Test Creature Golf",
                             "Test Cleric", "Test Martyr", "Test Shrine", "Test Ghost", "Test Boaster", "Test Power",
                             "Test Chandra", "Test Jace", "Test Grower", "Test Hold", "Test Dune"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerConditions2Test : public ::testing::Test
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
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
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
        resolveFromUnder(player, command, ges);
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

    Response::ResponseCode
    stackArrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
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

    /// Puts @p name on the battlefield outside any command.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        return place(player, name, ZoneNames::TABLE);
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Passes the turn round the table back to player 0 and moves to their upkeep.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(nextTurnCmd(players[game->getActivePlayer()]), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    }

    static int ageOf(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("AGE"));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void floatMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    int pool(Server_Player *player, QChar letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, letter))->getCount();
    }

    /// Answers the pending UnlessPay prompt: option 0 pays, 1 declines.
    void answer(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
        EXPECT_EQ(pending->responderId, player->getPlayerId());
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    Response::ResponseCode
    activateCmd(Server_Player *player, Server_Card *card, bool pay = false, const char *from = ZoneNames::TABLE)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_zone(from);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        cmd->set_pay_cost(pay);
        return send(player, command);
    }

    /// The newest ability on @p player's stack that was activated.
    static Server_Card *abilityOf(Server_Player *player)
    {
        Server_Card *found = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            found = card->isOfferedAbility() ? card : found;
        }
        return found;
    }

    static int countersOf(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(0)->getCount();
    }

    void undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }
};

} // namespace

/// The offer a card's Phase trigger put on its controller's stack, or nullptr.
static Server_Card *offerFrom(Server_Player *player, const Server_Card *source)
{
    for (Server_Card *offer : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (offer->isOfferedTrigger() && offer->getOfferedTriggerSource() == source) {
            return offer;
        }
    }
    return nullptr;
}

/// How many offers of @p source's triggers sit on the stack (earlier offers stay until resolved).
static int offerCount(Server_Player *player, const Server_Card *source)
{
    int n = 0;
    for (Server_Card *offer : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += offer->isOfferedTrigger() && offer->getOfferedTriggerSource() == source ? 1 : 0;
    }
    return n;
}

TEST_F(TriggerConditions2Test, AnAbilityOfAPermanentIsSeenByItsActivatorsWatcherOnly)
{
    startGame();
    Server_Card *construct = put(players[0], "Test Creature Alpha");
    Server_Card *theirs = put(players[2], "Test Creature Alpha");
    ASSERT_EQ(activateCmd(players[0], put(players[0], "Test Cleric")), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], construct), 1);
    EXPECT_EQ(offerCount(players[2], theirs), 0) << "ValidActivatingPlayer$ You";
    ASSERT_EQ(activateCmd(players[0], put(players[0], "Test Shrine")), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], construct), 1) << "neither an artifact nor a creature";
    ASSERT_EQ(activateCmd(players[0], place(players[0], "Test Ghost", ZoneNames::GRAVE), false, ZoneNames::GRAVE),
              Response::RespOk);
    EXPECT_EQ(offerCount(players[0], construct), 1) << "inZoneBattlefield: a graveyard ability does not count";
}

TEST_F(TriggerConditions2Test, AnOpponentsActivationOffersToEveryOtherPlayer)
{
    startGame();
    Server_Card *first = put(players[0], "Test Creature Bravo");
    Server_Card *third = put(players[2], "Test Creature Bravo");
    Server_Card *own = put(players[1], "Test Creature Bravo");
    Server_Card *martyr = put(players[1], "Test Martyr");
    ASSERT_EQ(activateCmd(players[1], martyr, true), Response::RespOk);
    EXPECT_FALSE(inZone(players[1], ZoneNames::TABLE, martyr)) << "sacrificed as the cost";
    EXPECT_EQ(offerCount(players[0], first), 1);
    EXPECT_EQ(offerCount(players[2], third), 1);
    EXPECT_EQ(offerCount(players[1], own), 0);
    // The source is gone by now; the trigger resolves all the same.
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offerFrom(players[0], first)), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
}

TEST_F(TriggerConditions2Test, ARefusedActivationOffersNothing)
{
    startGame();
    Server_Card *raider = put(players[0], "Test Creature Charlie");
    EXPECT_NE(activateCmd(players[0], put(players[0], "Test Boaster")), Response::RespOk) << "it has not attacked";
    EXPECT_EQ(offerCount(players[0], raider), 0);
}

TEST_F(TriggerConditions2Test, ABoastAbilityAndTheTriggersUndo)
{
    startGame();
    Server_Card *raider = put(players[0], "Test Creature Charlie");
    Server_Card *boaster = put(players[0], "Test Boaster");
    ASSERT_EQ(activateCmd(players[0], put(players[0], "Test Cleric")), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], raider), 0) << "not a boast ability";
    ASSERT_EQ(phaseCmd(players[0], 5), Response::RespOk);
    GameCommand attack;
    auto *declare = attack.MutableExtension(Command_DeclareAttacker::ext);
    declare->set_card_id(boaster->getId());
    declare->set_defender_player_id(players[1]->getPlayerId());
    declare->set_defender_card_id(-1);
    declare->set_force(true);
    ASSERT_EQ(send(players[0], attack), Response::RespOk);
    ASSERT_EQ(activateCmd(players[0], boaster), Response::RespOk);
    ASSERT_EQ(offerCount(players[0], raider), 1);
    ASSERT_EQ(resolveCmd(players[0], offerFrom(players[0], raider)), Response::RespOk);
    EXPECT_EQ(countersOf(raider, "P1P1"), 1);
    undoResolve(players[0]);
    EXPECT_EQ(countersOf(raider, "P1P1"), 0);
    EXPECT_EQ(offerCount(players[0], raider), 1);
}

TEST_F(TriggerConditions2Test, APowerUpAbility)
{
    startGame();
    Server_Card *marvel = put(players[0], "Test Creature Echo");
    Server_Card *power = put(players[0], "Test Power");
    Server_Card *cleric = put(players[0], "Test Cleric");
    const int before = offerCount(players[0], marvel);
    ASSERT_EQ(activateCmd(players[0], cleric), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], marvel), before);
    ASSERT_EQ(activateCmd(players[0], power), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], marvel), before + 1);
}

TEST_F(TriggerConditions2Test, ALoyaltyAbilityOfTheNamedPlaneswalker)
{
    startGame();
    Server_Card *monk = put(players[0], "Test Creature Delta");
    Server_Card *jace = put(players[0], "Test Jace");
    Server_Card *chandra = put(players[0], "Test Chandra");
    Server_Card *other = put(players[1], "Test Chandra");
    ASSERT_EQ(activateCmd(players[0], jace), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], monk), 0) << "not a Chandra";
    ASSERT_EQ(activateCmd(players[1], other), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], monk), 0) << "an opponent's Chandra";
    const int before = countersOf(chandra, "LOYALTY");
    ASSERT_EQ(activateCmd(players[0], chandra), Response::RespOk);
    EXPECT_EQ(offerCount(players[0], monk), 1);
    EXPECT_EQ(countersOf(chandra, "LOYALTY"), before + 1);
    GameCommand undo;
    undo.MutableExtension(Command_UndoMana::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(countersOf(chandra, "LOYALTY"), before);
    ASSERT_NE(abilityOf(players[0]), nullptr) << "only the payment is undone";
    EXPECT_EQ(offerCount(players[0], monk), 1) << "the ability is still on the stack, so it was still activated";
}

TEST_F(TriggerConditions2Test, CounterAddedValidSourceIsWhoPutTheCounter)
{
    startGame();
    Server_Card *knight = put(players[0], "Test Creature Foxtrot");
    Server_Card *turtles = put(players[0], "Test Creature Golf");
    Server_Card *target = put(players[0], "Test Cleric");
    const auto grow = [&](Server_Player *who) {
        ASSERT_EQ(activateCmd(who, put(who, "Test Grower")), Response::RespOk);
        Server_Card *ability = abilityOf(who);
        ASSERT_NE(ability, nullptr);
        ASSERT_EQ(arrowCmd(who, ability, players[0], target), Response::RespOk);
        ASSERT_EQ(resolveCmd(who, ability), Response::RespOk);
    };
    grow(players[1]);
    EXPECT_EQ(countersOf(target, "P1P1"), 1);
    EXPECT_EQ(offerCount(players[0], knight), 0) << "an opponent put it there";
    EXPECT_EQ(offerCount(players[0], turtles), 0);
    grow(players[0]);
    EXPECT_EQ(countersOf(target, "P1P1"), 2);
    EXPECT_EQ(offerCount(players[0], knight), 1);
    EXPECT_EQ(offerCount(players[0], turtles), 1);
    undoResolve(players[0]);
    EXPECT_EQ(countersOf(target, "P1P1"), 1);
    EXPECT_EQ(offerCount(players[0], knight), 0);
}

TEST_F(TriggerConditions2Test, APresenceGateReadsTheBattlefieldAndTheGraveyard)
{
    startGame();
    const auto enter = [&]() {
        Server_Card *hold = place(players[0], "Test Hold", ZoneNames::HAND);
        EXPECT_EQ(moveCmd(players[0], {hold}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        return hold;
    };
    // Other players' Deserts, in either zone, are not yours.
    put(players[1], "Test Dune");
    place(players[2], "Test Dune", ZoneNames::GRAVE);
    Server_Card *dune = nullptr;
    Server_Card *hold = enter();
    EXPECT_EQ(offerCount(players[0], hold), 0);
    ASSERT_EQ(moveCmd(players[0], {hold}, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);

    dune = place(players[0], "Test Dune", ZoneNames::GRAVE);
    ASSERT_EQ(moveCmd(players[0], {hold}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offerCount(players[0], hold), 1) << "a Desert card in your graveyard";
    // Still true on resolution from the other zone.
    ASSERT_EQ(moveCmd(players[0], {dune}, ZoneNames::GRAVE, ZoneNames::TABLE), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offerFrom(players[0], hold)), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 3);

    // True when it triggered, false when it resolves: nothing happens (CR 603.4).
    ASSERT_EQ(moveCmd(players[0], {hold}, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {hold}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offerCount(players[0], hold), 1);
    ASSERT_EQ(moveCmd(players[0], {dune}, ZoneNames::TABLE, ZoneNames::EXILE), Response::RespOk);
    resolveCmd(players[0], offerFrom(players[0], hold));
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

TEST_F(TriggerConditions2Test, TheActivatedAbilityIsCopied)
{
    startGame();
    Server_Card *copier = put(players[0], "Test Copier");
    ASSERT_EQ(activateCmd(players[0], put(players[0], "Test Cleric")), Response::RespOk);
    Server_Card *original = abilityOf(players[0]);
    ASSERT_NE(original, nullptr);
    ASSERT_EQ(offerCount(players[0], copier), 1);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offerFrom(players[0], copier)), Response::RespOk);
    Server_Card *copy = abilityOf(players[0]);
    ASSERT_NE(copy, nullptr);
    ASSERT_NE(copy, original);
    EXPECT_EQ(offerCount(players[0], copier), 0) << "a copy is not activated";
    undoResolve(players[0]);
    EXPECT_EQ(abilityOf(players[0]), original);
    ASSERT_EQ(resolveCmd(players[0], offerFrom(players[0], copier)), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], abilityOf(players[0])), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], original), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 2);
}
