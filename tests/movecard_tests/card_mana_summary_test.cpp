/** @file card_mana_summary_test.cpp
 *  @brief web#854: the per-card mana summary (ServerInfo_Card.mana, Event_CardEffectsChanged) says what the server's
 *         mana rules would offer, follows the board, and matches what a rejoining client gets. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/event_card_effects_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

/// Follows the mana summaries of Event_CardEffectsChanged as a client does.
class FollowingUserInterface : public Server_AbstractUserInterface
{
public:
    FollowingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
            if (!event.HasExtension(Event_CardEffectsChanged::ext)) {
                continue;
            }
            for (const auto &card : event.GetExtension(Event_CardEffectsChanged::ext).cards()) {
                const QPair<int, int> key{card.player_id(), card.card_id()};
                ++entries[key];
                if (card.has_mana()) {
                    shown[key] = card.mana();
                } else {
                    shown.remove(key);
                }
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QMap<QPair<int, int>, int> entries;
    QMap<QPair<int, int>, ServerInfo_CardMana> shown;
};

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"grove", "Name:Test Grove\nTypes:Basic Land Forest\n"},
    {"plains", "Name:Test Steppe\nTypes:Basic Land Plains\n"},
    {"tower", "Name:Test Tower\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo U W\n"},
    {"ring", "Name:Test Ring\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"signet", "Name:Test Signet\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ 1 T | Produced$ W U\n"},
    {"pain", "Name:Test Pain\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo W U | SubAbility$ DBPain\n"
             "A:AB$ Mana | Cost$ T | Produced$ C\nSVar:DBPain:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"},
    {"hoard", "Name:Test Hoard\nTypes:Artifact Treasure\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ Any\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"ruin", "Name:Test Ruin\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ U | IsPresent$ Plains.YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"grant", "Name:Test Grant\nManaCost:2 G\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Tap | Description$ x\n"
              "SVar:Tap:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"drawland", "Name:Test Drawland\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
                 "A:AB$ Mana | Cost$ T | Produced$ U | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Sacrifice | SacValid$ Self\n"},
};

const char *kDeck[] = {"Test Grove",  "Test Grove", "Test Steppe",  "Test Tower", "Test Ring",
                       "Test Signet", "Test Pain",  "Test Hoard",   "Test Elf",   "Test Ruin",
                       "Test Bear",   "Test Grant", "Test Drawland"};

class CardManaSummaryTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    FollowingUserInterface *uis[3] = {}; ///< the permanents' controller, an opponent, a spectator
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    bool automate = true;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new FollowingUserInterface(&server, users[i]);
        }
        startGame();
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
                          .spectatorsAllowed = true,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        game->addPlayer(uis[0], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[1], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[2], rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            DeckList deck;
            for (const char *name : kDeck) {
                deck.addCard(name, "main");
            }
            for (int n = 0; n < 20; ++n) {
                deck.addCard("Test Grove", "main");
            }
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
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

    /// Runs a client's command and delivers its events to every client.
    void send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    void moveByCommand(Server_Player *player, Server_Card *card, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        send(player, command);
    }

    /// Takes the card called @p name from the hand or library to @p to; the last step is a client's move.
    Server_Card *put(Server_Player *player, const char *name, const char *to)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_Card *found = nullptr;
        for (Server_Card *card : hand->getCards()) {
            found = card->getName() == QLatin1String(name) ? card : found;
        }
        const QList<Server_Card *> library = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < library.size() && !found; ++i) {
            if (library[i]->getName() == QLatin1String(name)) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, hand, 0, 0), Response::RespOk);
                found = library[i];
            }
        }
        if (!found) {
            ADD_FAILURE() << "no " << name;
            return nullptr;
        }
        moveByCommand(player, found, to);
        EXPECT_EQ(found->getZone(), zone(player, to));
        return found;
    }

    void turnFace(Server_Card *card, bool down)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(down);
        send(players[0], command);
    }

    void tapAttr(Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        send(players[0], command);
    }

    void nextTurn()
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        send(players[game->turn().getActivePlayer()], command);
    }

    static QPair<int, int> keyOf(const Server_Card *card)
    {
        return {card->getZone()->getPlayer()->getPlayerId(), card->getId()};
    }

    /// What every client shows for @p card; fails when they differ or were told nothing.
    ServerInfo_CardMana shownMana(const Server_Card *card)
    {
        const QPair<int, int> key = keyOf(card);
        EXPECT_TRUE(uis[0]->shown.contains(key)) << card->getName().toStdString() << " was told no mana";
        for (int viewer = 1; viewer < 3; ++viewer) {
            EXPECT_EQ(uis[viewer]->shown.value(key).SerializeAsString(), uis[0]->shown.value(key).SerializeAsString());
        }
        return uis[0]->shown.value(key);
    }

    /// The one ability of @p mana that adds @p produces.
    static ServerInfo_CardMana::Ability ability(const ServerInfo_CardMana &mana, const char *produces)
    {
        for (const auto &a : mana.abilities()) {
            if (a.produces() == produces) {
                return a;
            }
        }
        ADD_FAILURE() << "no ability producing " << produces << " in " << mana.ShortDebugString();
        return {};
    }

    /// Each usable ability shown for @p card is one checkAny() offers for it (web#854's "no second rule").
    void expectOfferedByCheckAny(Server_Card *card)
    {
        ASSERT_FALSE(card->getTapped());
        const ServerInfo_CardMana mana = shownMana(card);
        const ManaTapper tapper(game, players[0], server.library);
        const ManaTapResult offered = tapper.checkAny(card, {});
        for (const auto &a : mana.abilities()) {
            if (a.refusal() != ServerInfo_CardMana::NONE) {
                continue;
            }
            const QString produces = QString::fromStdString(a.produces());
            const QString key = QString::fromStdString(a.ability_key());
            bool found = false;
            if (offered.status == ManaTapResult::Done) {
                QString added = offered.produced;
                QString told = a.choose() ? produces : produces.repeated(a.amount());
                std::sort(added.begin(), added.end());
                std::sort(told.begin(), told.end());
                found = added == told && offered.abilityIndex == a.ability_index() && offered.abilityKey == key;
            }
            for (const ManaChoiceOption &option : offered.detailedOptions) {
                // A choice is offered letter by letter.
                const bool sameMana = a.choose() ? produces.contains(option.mana) : option.mana == produces;
                found = found || (sameMana && option.amount == a.amount() && option.abilityIndex == a.ability_index() &&
                                  option.abilityKey == key);
            }
            EXPECT_TRUE(found) << card->getName().toStdString() << ": " << a.ShortDebugString();
        }
    }

    /// Every client that followed the events shows for each permanent what it would get if it rejoined now.
    void expectSameAsRejoining()
    {
        for (int viewer = 0; viewer < 3; ++viewer) {
            for (Server_Player *owner : players) {
                ServerInfo_Zone info;
                zone(owner, ZoneNames::TABLE)->getInfo(&info, viewer < 2 ? players[viewer] : nullptr, false);
                for (const ServerInfo_Card &card : info.card_list()) {
                    const QPair<int, int> key{owner->getPlayerId(), card.id()};
                    EXPECT_EQ(uis[viewer]->shown.contains(key), card.has_mana()) << "card " << card.id();
                    EXPECT_EQ(uis[viewer]->shown.value(key).SerializeAsString(), card.mana().SerializeAsString())
                        << "viewer " << viewer << ", card " << card.id();
                }
            }
        }
    }
};

TEST_F(CardManaSummaryTest, ABasicLandHasOneAbility)
{
    Server_Card *grove = put(players[0], "Test Grove", ZoneNames::TABLE);
    ASSERT_NE(grove, nullptr);
    const ServerInfo_CardMana mana = shownMana(grove);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "G");
    EXPECT_TRUE(mana.abilities(0).taps());
    EXPECT_FALSE(mana.abilities(0).choose());
    EXPECT_EQ(mana.abilities(0).amount(), 1);
    EXPECT_EQ(mana.abilities(0).refusal(), ServerInfo_CardMana::NONE);
    EXPECT_FALSE(mana.unmodelled());
    expectOfferedByCheckAny(grove);
}

TEST_F(CardManaSummaryTest, ATwoColourLandIsAChoiceInWubrgOrder)
{
    Server_Card *tower = put(players[0], "Test Tower", ZoneNames::TABLE);
    ASSERT_NE(tower, nullptr);
    const ServerInfo_CardMana mana = shownMana(tower);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "WU");
    EXPECT_TRUE(mana.abilities(0).choose());
    EXPECT_EQ(mana.abilities(0).amount(), 1);
    expectOfferedByCheckAny(tower);
}

TEST_F(CardManaSummaryTest, ATwoColourlessRockAddsBoth)
{
    Server_Card *ring = put(players[0], "Test Ring", ZoneNames::TABLE);
    ASSERT_NE(ring, nullptr);
    const ServerInfo_CardMana mana = shownMana(ring);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "C");
    EXPECT_EQ(mana.abilities(0).amount(), 2);
    EXPECT_FALSE(mana.abilities(0).choose());
    expectOfferedByCheckAny(ring);
}

TEST_F(CardManaSummaryTest, ASignetSaysItsOwnManaCostAndIsUsableWithAnEmptyPool)
{
    Server_Card *signet = put(players[0], "Test Signet", ZoneNames::TABLE);
    ASSERT_NE(signet, nullptr);
    const ServerInfo_CardMana mana = shownMana(signet);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "WU");
    EXPECT_FALSE(mana.abilities(0).choose());
    EXPECT_EQ(mana.abilities(0).mana_cost(), "{1}");
    EXPECT_EQ(mana.abilities(0).refusal(), ServerInfo_CardMana::NONE);

    // checkAny() offers it once the pool can pay.
    Server_Card *grove = put(players[0], "Test Grove", ZoneNames::TABLE);
    ASSERT_NE(grove, nullptr);
    GameCommand command;
    command.MutableExtension(Command_TapForMana::ext)->set_card_id(grove->getId());
    send(players[0], command);
    expectOfferedByCheckAny(signet);
}

TEST_F(CardManaSummaryTest, APainLandListsTheFreeAbilityFirst)
{
    Server_Card *pain = put(players[0], "Test Pain", ZoneNames::TABLE);
    ASSERT_NE(pain, nullptr);
    const ServerInfo_CardMana mana = shownMana(pain);
    ASSERT_EQ(mana.abilities_size(), 2);
    EXPECT_EQ(mana.abilities(0).produces(), "C");
    EXPECT_EQ(mana.abilities(0).ability_index(), 1);
    EXPECT_EQ(mana.abilities(0).self_damage(), 0);
    EXPECT_EQ(mana.abilities(1).produces(), "WU");
    EXPECT_EQ(mana.abilities(1).ability_index(), 0);
    EXPECT_EQ(mana.abilities(1).self_damage(), 1);
    expectOfferedByCheckAny(pain);
}

TEST_F(CardManaSummaryTest, ATreasureSacrificesItself)
{
    Server_Card *hoard = put(players[0], "Test Hoard", ZoneNames::TABLE);
    ASSERT_NE(hoard, nullptr);
    const ServerInfo_CardMana mana = shownMana(hoard);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "WUBRG");
    EXPECT_TRUE(mana.abilities(0).choose());
    EXPECT_TRUE(mana.abilities(0).sacrifices_self());
    expectOfferedByCheckAny(hoard);
}

TEST_F(CardManaSummaryTest, AManaCreatureIsSickUntilItsControllersNextTurn)
{
    Server_Card *elf = put(players[0], "Test Elf", ZoneNames::TABLE);
    ASSERT_NE(elf, nullptr);
    ASSERT_TRUE(elf->getSummoningSick());
    EXPECT_EQ(ability(shownMana(elf), "G").refusal(), ServerInfo_CardMana::SUMMONING_SICK);

    nextTurn(); // the opponent's turn
    nextTurn();
    ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    EXPECT_EQ(ability(shownMana(elf), "G").refusal(), ServerInfo_CardMana::NONE);
    expectOfferedByCheckAny(elf);
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryTest, AConditionIsReportedAndSentOncePerFlip)
{
    Server_Card *ruin = put(players[0], "Test Ruin", ZoneNames::TABLE);
    ASSERT_NE(ruin, nullptr);
    EXPECT_EQ(ability(shownMana(ruin), "U").refusal(), ServerInfo_CardMana::CONDITION_FALSE);
    EXPECT_TRUE(ability(shownMana(ruin), "U").dynamic());

    uis[0]->entries.clear();
    Server_Card *steppe = put(players[0], "Test Steppe", ZoneNames::TABLE);
    ASSERT_NE(steppe, nullptr);
    EXPECT_EQ(ability(shownMana(ruin), "U").refusal(), ServerInfo_CardMana::NONE);
    EXPECT_EQ(uis[0]->entries.value(keyOf(ruin)), 1);
    expectOfferedByCheckAny(ruin);

    uis[0]->entries.clear();
    moveByCommand(players[0], steppe, ZoneNames::GRAVE);
    EXPECT_EQ(ability(shownMana(ruin), "U").refusal(), ServerInfo_CardMana::CONDITION_FALSE);
    EXPECT_EQ(uis[0]->entries.value(keyOf(ruin)), 1);
}

TEST_F(CardManaSummaryTest, AGrantedAbilityComesAndGoesWithItsSource)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setSummoningSick(false);
    EXPECT_EQ(shownMana(bear).abilities_size(), 0);
    Server_Card *grant = put(players[0], "Test Grant", ZoneNames::TABLE);
    ASSERT_NE(grant, nullptr);
    const ServerInfo_CardMana mana = shownMana(bear);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_FALSE(mana.abilities(0).ability_key().empty());
    expectOfferedByCheckAny(bear);

    uis[0]->entries.clear();
    moveByCommand(players[0], grant, ZoneNames::GRAVE);
    EXPECT_EQ(uis[0]->entries.value(keyOf(bear)), 1);
    EXPECT_EQ(shownMana(bear).abilities_size(), 0);
}

TEST_F(CardManaSummaryTest, TappingAndUntappingSendNothing)
{
    Server_Card *grove = put(players[0], "Test Grove", ZoneNames::TABLE);
    ASSERT_NE(grove, nullptr);
    uis[0]->entries.clear();
    tapAttr(grove, true);
    ASSERT_TRUE(grove->getTapped());
    tapAttr(grove, false);
    EXPECT_TRUE(uis[0]->entries.isEmpty());
    EXPECT_EQ(ability(shownMana(grove), "G").refusal(), ServerInfo_CardMana::NONE);
}

TEST_F(CardManaSummaryTest, AFaceDownCardHasNoMana)
{
    Server_Card *tower = put(players[0], "Test Tower", ZoneNames::TABLE);
    ASSERT_NE(tower, nullptr);
    turnFace(tower, true);
    ASSERT_TRUE(tower->getFaceDown());
    for (auto *ui : uis) {
        ui->shown.remove(keyOf(tower)); // what a client does as a card turns face down
    }
    // Something else changes the board: the face-down card is still told nothing.
    put(players[0], "Test Grove", ZoneNames::TABLE);
    EXPECT_FALSE(uis[0]->shown.contains(keyOf(tower)));
    expectSameAsRejoining();

    turnFace(tower, false);
    EXPECT_EQ(shownMana(tower).abilities_size(), 1);
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryTest, ARejoiningClientGetsWhatTheEventsSaid)
{
    for (const char *name : {"Test Grove", "Test Tower", "Test Signet", "Test Elf", "Test Ruin", "Test Bear",
                             "Test Grant", "Test Drawland"}) {
        ASSERT_NE(put(players[0], name, ZoneNames::TABLE), nullptr);
    }
    ASSERT_NE(put(players[1], "Test Pain", ZoneNames::TABLE), nullptr);
    EXPECT_EQ(uis[0]->shown.size(), 9);
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryTest, AnAbilityTheServerDoesNotModelIsSaid)
{
    Server_Card *drawland = put(players[0], "Test Drawland", ZoneNames::TABLE);
    ASSERT_NE(drawland, nullptr);
    const ServerInfo_CardMana mana = shownMana(drawland);
    EXPECT_TRUE(mana.unmodelled());
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "C");
}

TEST_F(CardManaSummaryTest, EachUsableAbilityIsOneCheckAnyOffers)
{
    QList<Server_Card *> cards;
    for (const char *name : {"Test Grove", "Test Tower", "Test Ring", "Test Signet", "Test Pain", "Test Hoard",
                             "Test Elf", "Test Ruin", "Test Bear", "Test Grant", "Test Steppe"}) {
        cards.append(put(players[0], name, ZoneNames::TABLE));
        ASSERT_NE(cards.last(), nullptr);
    }
    nextTurn();
    nextTurn();
    // The Signet's own {1} must be in the pool for checkAny() to offer it.
    GameCommand command;
    command.MutableExtension(Command_TapForMana::ext)
        ->set_card_id(put(players[0], "Test Grove", ZoneNames::TABLE)->getId());
    send(players[0], command);

    int usable = 0;
    for (Server_Card *card : cards) {
        if (!card->getTapped() && uis[0]->shown.value(keyOf(card)).abilities_size() > 0) {
            expectOfferedByCheckAny(card);
            ++usable;
        }
    }
    EXPECT_EQ(usable, 10); // every one of them but Test Grant, which only gives the ability
}

class CardManaSummaryManualTest : public CardManaSummaryTest
{
protected:
    CardManaSummaryManualTest()
    {
        automate = false;
    }
};

TEST_F(CardManaSummaryManualTest, AGameWithoutAutomationSaysNothing)
{
    Server_Card *grove = put(players[0], "Test Grove", ZoneNames::TABLE);
    ASSERT_NE(grove, nullptr);
    game->turn().setActivePlayer(1);
    for (auto *ui : uis) {
        EXPECT_TRUE(ui->shown.isEmpty());
        EXPECT_TRUE(ui->entries.isEmpty());
    }
    ServerInfo_Zone info;
    zone(players[0], ZoneNames::TABLE)->getInfo(&info, players[0], false);
    ASSERT_EQ(info.card_list_size(), 1);
    EXPECT_FALSE(info.card_list(0).has_mana());
}

} // namespace
