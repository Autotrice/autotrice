/** @file train_t8_796b_planned_player_counters_test.cpp
 *  @brief t8-796b: energy an earlier link gains is visible to later Max$, unless and Subtract reads
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Returns the lowest number unless the test queued draws: then each call takes the next one, so a number drawn
/// twice by mistake is visible as a different value.
class QuietRng : public RNG_Abstract
{
public:
    QList<unsigned int> queued;
    unsigned int rand(int min, int) override
    {
        return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();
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
    // Galvanic Discharge's shape: get energy, pick up to all of it, pay that much, draw that many.
    {"discharge", "Name:Test Discharge\nManaCost:R\nTypes:Instant\n"
                  "A:SP$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ 3 | SubAbility$ DBChoose\n"
                  "SVar:DBChoose:DB$ ChooseNumber | Defined$ You | Min$ 0 | Max$ E | SubAbility$ DBPay\n"
                  "SVar:DBPay:DB$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ X | Subtract$ True | "
                  "SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X\n"
                  "SVar:E:Count$YourCountersEnergy\nSVar:X:Count$ChosenNumber\n"},
    // The same payment as an unless cost.
    {"unlesspay", "Name:Test Unless Pay\nManaCost:R\nTypes:Instant\n"
                  "A:SP$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ 2 | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | UnlessCost$ PayEnergy<2> | UnlessPayer$ You | "
                  "UnlessSwitched$ True\n"},
    // Galvanic Discharge's real shape: the damage-like effect happens unless the energy picked is paid.
    {"galvanic", "Name:Test Galvanic\nManaCost:R\nTypes:Instant\n"
                 "A:SP$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ 3 | SubAbility$ DBChoose\n"
                 "SVar:DBChoose:DB$ ChooseNumber | Defined$ You | Min$ 0 | Max$ E | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | UnlessCost$ PayEnergy<X> | UnlessPayer$ You | "
                 "UnlessSwitched$ True\n"
                 "SVar:E:Count$YourCountersEnergy\nSVar:X:Count$ChosenNumber\n"},
    {"targetbear", "Name:Test Target Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:4/4\n"},
    // Galvanic Discharge's real script: the bound is read when the number is asked, after the spell gave its energy.
    {"realgalvanic", "Name:Galvanic Discharge\nManaCost:R\nTypes:Instant\n"
                     "A:SP$ PutCounter | Defined$ You | AILogic$ PayEnergy | CounterType$ ENERGY | CounterNum$ 3 | "
                     "SubAbility$ DBChooseNumber | SpellDescription$ x\n"
                     "SVar:DBChooseNumber:DB$ ChooseNumber | Max$ Max | ListTitle$ amount of energy to pay | "
                     "SubAbility$ DBDealDamage\n"
                     "SVar:DBDealDamage:DB$ DealDamage | ValidTgts$ Creature,Planeswalker | TgtPrompt$ Select target "
                     "creature or planeswalker | NumDmg$ X | UnlessCost$ PayEnergy<X> | UnlessPayer$ You | "
                     "UnlessSwitched$ True | StackDescription$ CARDNAME deals that much damage to that permanent.\n"
                     "SVar:Max:Count$YourCountersEnergy\nSVar:X:Count$ChosenNumber\n"},
    // A doubler of the caster's energy, and a spell giving 2 then asking 3 (only enough once doubled).
    {"refinery", "Name:Test Refinery\nManaCost:2\nTypes:Artifact\n"
                 "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ValidCounterType$ ENERGY | "
                 "ReplaceWith$ Double | Description$ twice\n"
                 "SVar:Double:DB$ ReplaceCounter | ValidCounterType$ ENERGY | Amount$ Y\n"
                 "SVar:Y:ReplaceCount$CounterNum/Twice\n"},
    {"doubled", "Name:Test Doubled\nManaCost:R\nTypes:Instant\n"
                "A:SP$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ 2 | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | UnlessCost$ PayEnergy<3> | UnlessPayer$ You | "
                "UnlessSwitched$ True\n"},
    // A gated gain that fails (nothing on the board is a Dragon): the payer has no energy to offer.
    {"gated", "Name:Test Gated\nManaCost:R\nTypes:Instant\n"
              "A:SP$ PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ 2 | "
              "ConditionCheckSVar$ Z | ConditionSVarCompare$ GE1 | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | UnlessCost$ PayEnergy<2> | UnlessPayer$ You | "
              "UnlessSwitched$ True\n"
              "SVar:Z:Count$Valid Dragon.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Discharge", "Test Unless Pay", "Test Galvanic", "Galvanic Discharge",
                             "Test Target Bear", "Test Refinery", "Test Doubled", "Test Gated"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8796bGame : public ::testing::Test
{
protected:
    QuietRng testRng;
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
        ResponseContainer rc(0);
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Puts @p count bears in the first player's hand (the opening hand isn't drawn here).
    void fillHand(int count)
    {
        for (int i = 0; i < count; ++i) {
            const QList<Server_Card *> cards = zone(players[0], ZoneNames::DECK)->getCards();
            int index = 0;
            while (index < cards.size() && cards[index]->getName() != QLatin1String("Test Bear")) {
                ++index;
            }
            ASSERT_LT(index, cards.size());
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::HAND), 0, 0),
                      Response::RespOk);
        }
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

int energyOf(Server_Player *p)
{
    for (const Server_Counter *counter : p->getCounters()) {
        if (counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
            return counter->getCount();
        }
    }
    return -1;
}

// A player with no energy gets three from the spell, then can choose among 0..3 and pay what they chose.
TEST_F(T8796bGame, EnergyGainedByAnEarlierLinkBoundsTheChosenNumberAndPaysIt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Discharge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << noticeText(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 4); // 0 .. 3
    GameEventStorage picked;
    ASSERT_EQ(answer(2, picked), Response::RespOk) << noticeText(picked).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(energyOf(players[0]), 1);
    EXPECT_EQ(handSize(players[0]), hand + 2);
}

TEST_F(T8796bGame, PayingAllTheGainedEnergyIsAllowed)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Discharge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage picked;
    ASSERT_EQ(answer(3, picked), Response::RespOk) << noticeText(picked).toStdString();
    EXPECT_EQ(energyOf(players[0]), 0);
}

// An unless cost of PayEnergy is payable out of energy the spell itself just gave.
TEST_F(T8796bGame, AnUnlessEnergyCostCountsEnergyAnEarlierLinkGains)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Unless Pay", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the payer can pay with the energy just gained";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage paid;
    ASSERT_EQ(answer(0, paid), Response::RespOk) << noticeText(paid).toStdString();
    EXPECT_EQ(energyOf(players[0]), 0);
    EXPECT_EQ(handSize(players[0]), hand + 1);
}

// The late-expanded unless (`PayEnergy<X>`, X the chosen number) sees the energy the spell gave.
TEST_F(T8796bGame, AnUnlessEnergyCostOfTheChosenNumberCountsTheGainedEnergy)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Galvanic", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << noticeText(ges).toStdString();
    GameEventStorage picked;
    ASSERT_EQ(answer(3, picked), Response::RespOk) << noticeText(picked).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "paying 3 of the 3 gained energy is offered";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage paid;
    ASSERT_EQ(answer(0, paid), Response::RespOk) << noticeText(paid).toStdString();
    EXPECT_EQ(energyOf(players[0]), 0);
    EXPECT_EQ(handSize(players[0]), hand + 3);
}

// A doubler of the gain makes a payment of 3 possible after a gain of 2.
TEST_F(T8796bGame, AnUnlessEnergyCostCountsTheDoubledGain)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Refinery"), nullptr);
    Server_Card *spell = put(players[0], "Test Doubled", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << noticeText(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage paid;
    ASSERT_EQ(answer(0, paid), Response::RespOk) << noticeText(paid).toStdString();
    EXPECT_EQ(energyOf(players[0]), 1);
}

// A gain whose condition fails is not counted: nothing is offered, and the resolve is not refused.
TEST_F(T8796bGame, AGatedEnergyGainIsNotCountedForTheUnlessCost)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Gated", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no question for a payment that can't be made";
    EXPECT_TRUE(noticeText(ges).isEmpty()) << noticeText(ges).toStdString();
}

// Undoing the gain and the payment together ends at the old energy.
TEST_F(T8796bGame, UndoingTheGainAndThePaymentRestoresTheEnergy)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Galvanic", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int before = qMax(0, energyOf(players[0])); // -1: no energy counter yet
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    GameEventStorage picked;
    ASSERT_EQ(answer(2, picked), Response::RespOk) << noticeText(picked).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage paid;
    ASSERT_EQ(answer(0, paid), Response::RespOk) << noticeText(paid).toStdString();
    EXPECT_EQ(energyOf(players[0]), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(qMax(0, energyOf(players[0])), before);
}

// The real script, from no energy: the offer's maximum counts the three just gained, and the damage follows the pick.
TEST_F(T8796bGame, TheRealGalvanicDischargeAsksUpToTheEnergyItJustGave)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Target Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], "Galvanic Discharge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_LE(energyOf(players[0]), 0);
    GameCommand command;
    auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(players[0]->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(spell->getId());
    arrow->set_target_player_id(players[1]->getPlayerId());
    arrow->set_target_zone(ZoneNames::TABLE);
    arrow->set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, arrowEvents), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << noticeText(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 4); // 0 .. 3
    GameEventStorage picked;
    ASSERT_EQ(answer(2, picked), Response::RespOk) << noticeText(picked).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage paid;
        ASSERT_EQ(answer(0, paid), Response::RespOk) << noticeText(paid).toStdString();
    }
    EXPECT_EQ(energyOf(players[0]), 1);
    EXPECT_EQ(bear->getDamage(), 2);
}

} // namespace
