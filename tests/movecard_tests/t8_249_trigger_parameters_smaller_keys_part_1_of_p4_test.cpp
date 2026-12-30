/** @file t8_249_trigger_parameters_smaller_keys_part_1_of_p4_test.cpp
 *  @brief TRAIN-T8-249-TRIGGER-PARAMETERS-SMALLER-KEYS-PART-1-OF-P4: DamageDealtOnce AtLeastOneInstance is judged per
 *         damage instance, not on the offer's total; ChangesZoneAll ValidCause$ LandAbility with InvertValidCause$.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Costs nothing, so the test never pays mana; each ability hits every opponent for a fixed amount.
    {"pinger", "Name:Test Pinger\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"
               "A:AB$ DealDamage | Cost$ 0 | Defined$ Opponent | NumDmg$ 2\n"
               "A:AB$ DealDamage | Cost$ 0 | Defined$ Opponent | NumDmg$ 1\n"
               "A:AB$ DealDamage | Cost$ 0 | Defined$ Opponent | NumDmg$ 3\n"},
    {"damage_watcher", "Name:Test Damage Watcher\nManaCost:2\nTypes:Enchantment\n"
                       "T:Mode$ DamageDealtOnce | ValidSource$ Card.YouCtrl | AtLeastOneInstance$ EQ2 | "
                       "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                       "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Deep Gnome Terramancer's shape: lands entering an opponent's battlefield, but only when NOT played.
    {"unplayed_land_watcher", "Name:Test Unplayed Land Watcher\nManaCost:2\nTypes:Enchantment\n"
                              "T:Mode$ ChangesZoneAll | ValidCards$ Land.OppCtrl | ValidCause$ LandAbility | "
                              "InvertValidCause$ True | Destination$ Battlefield | TriggerZones$ Battlefield | "
                              "ResolvedLimit$ 1 | Execute$ TrigLife\n"
                              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"played_land_watcher", "Name:Test Played Land Watcher\nManaCost:2\nTypes:Enchantment\n"
                            "T:Mode$ ChangesZoneAll | ValidCards$ Land.OppCtrl | ValidCause$ LandAbility | "
                            "Destination$ Battlefield | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"any_land_watcher", "Name:Test Any Land Watcher\nManaCost:2\nTypes:Enchantment\n"
                         "T:Mode$ ChangesZoneAll | ValidCards$ Land | Destination$ Battlefield | "
                         "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"ramp", "Name:Test Ramp\nManaCost:G\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land | ChangeNum$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Pinger", "Test Damage Watcher", "Test Unplayed Land Watcher",
                             "Test Played Land Watcher", "Test Any Land Watcher", "Test Ramp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8249TriggerParametersSmallerKeysPart1OfP4Test : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    /// Resolves @p card and, when it asks which card to take (a library search), takes the first option.
    void resolveAndTakeFirst(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        unsigned promptId = 0;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                promptId = event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id();
            }
        }
        ges.sendToGame(game);
        ASSERT_NE(promptId, 0u) << "the search asks which land to take";
        GameCommand answer;
        auto *pick = answer.MutableExtension(Command_PromptResponse::ext);
        pick->set_prompt_id(promptId);
        pick->add_option(0);
        GameEventStorage done;
        ASSERT_EQ(player->processGameCommand(answer, rc, done), Response::RespOk);
        done.sendToGame(game);
    }

    /// Activates ability @p index of @p card and resolves the ability on the stack.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        ASSERT_EQ(send(player, command), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        GameEventStorage ges;
        ASSERT_EQ(resolve(player, ability, ges), Response::RespOk);
        ges.sendToGame(game);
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
};

// DamageDealtOnce$ AtLeastOneInstance$ EQ2: one offer when a single hit dealt exactly 2, even when the source hit
// several things at once.
TEST_F(T8249TriggerParametersSmallerKeysPart1OfP4Test, AtLeastOneInstanceOffersWhenOneHitIsExactlyTwo)
{
    startGame();
    put(players[0], "Test Damage Watcher");
    Server_Card *pinger = put(players[0], "Test Pinger");
    ASSERT_NE(pinger, nullptr);
    activateAndResolve(players[0], pinger, 0); // 2 to each opponent
    EXPECT_EQ(offers(players[0]).size(), 1) << "one offer for the source, though two hits were 2";
}

// The offer's total is 1 + 1 = 2, but no single hit was 2: AtLeastOneInstance does not match the total.
TEST_F(T8249TriggerParametersSmallerKeysPart1OfP4Test, AtLeastOneInstanceIsNotTheOffersTotal)
{
    startGame();
    put(players[0], "Test Damage Watcher");
    Server_Card *pinger = put(players[0], "Test Pinger");
    ASSERT_NE(pinger, nullptr);
    activateAndResolve(players[0], pinger, 1); // 1 to each opponent
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(T8249TriggerParametersSmallerKeysPart1OfP4Test, AtLeastOneInstanceDoesNotMatchAnotherAmount)
{
    startGame();
    put(players[0], "Test Damage Watcher");
    Server_Card *pinger = put(players[0], "Test Pinger");
    ASSERT_NE(pinger, nullptr);
    activateAndResolve(players[0], pinger, 2); // 3 to each opponent
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// ChangesZoneAll ValidCause$ LandAbility: a land a player plays has that cause. The watcher sits on the non-active
// player, so the active player's land is an opponent's.
TEST_F(T8249TriggerParametersSmallerKeysPart1OfP4Test, APlayedLandHasTheLandAbilityCause)
{
    startGame();
    put(players[1], "Test Played Land Watcher");
    Server_Card *land = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(moveCmd(players[0], land, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 1);
}

// A land an effect puts onto the battlefield is not played.
TEST_F(T8249TriggerParametersSmallerKeysPart1OfP4Test, ALandPutByAnEffectIsNotAPlayedLand)
{
    startGame();
    put(players[1], "Test Played Land Watcher");
    Server_Card *spell = put(players[0], "Test Ramp", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], spell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    resolveAndTakeFirst(players[0], spell);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

// InvertValidCause$ True: the played land is the cause the trigger does not want.
TEST_F(T8249TriggerParametersSmallerKeysPart1OfP4Test, InvertedLandCauseSkipsAPlayedLand)
{
    startGame();
    put(players[1], "Test Unplayed Land Watcher");
    Server_Card *land = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_NE(land, nullptr);
    ASSERT_EQ(moveCmd(players[0], land, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(T8249TriggerParametersSmallerKeysPart1OfP4Test, InvertedLandCauseOffersALandPutByAnEffect)
{
    startGame();
    put(players[1], "Test Unplayed Land Watcher");
    put(players[1], "Test Any Land Watcher");
    Server_Card *spell = put(players[0], "Test Ramp", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], spell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    resolveAndTakeFirst(players[0], spell);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "the land entered";
    EXPECT_EQ(offers(players[1]).size(), 2) << "the plain watcher and the inverted-cause one";
}

} // namespace
