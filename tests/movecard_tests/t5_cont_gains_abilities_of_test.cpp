/** @file t5_cont_gains_abilities_of_test.cpp
 *  @brief GRANTED-ABILITIES-REST: `GainsValidAbilities$` filters and `GainsAbilitiesOfDefined$ Self|ChosenCard` on
 *         `GainsAbilitiesOf$` statics: only the named abilities are offered, read from the live board.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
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
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/card_script_library.h>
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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Loyal Source", "Loyal Thief", "Mana Source", "NonMana Thief", "Defined Walker", "Defined Host",
          "Chosen Fence", "Chosen Source", "Grave Host", "Aim Source", "Aim Thief"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GainsAbilitiesOfTest : public ::testing::Test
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
        server.library.addScript("loyalSource", "Name:Loyal Source\nManaCost:2\nTypes:Planeswalker Test\nLoyalty:3\n"
                                                "A:AB$ Proliferate | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True\n"
                                                "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n");
        server.library.addScript("loyalThief",
                                 "Name:Loyal Thief\nManaCost:2\nTypes:Planeswalker Test\nLoyalty:3\n"
                                 "S:Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Planeswalker.Other | "
                                 "GainsValidAbilities$ Activated.Loyalty\n");
        server.library.addScript("manaSource", "Name:Mana Source\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                               "A:AB$ Mana | Cost$ T | Produced$ G\n"
                                               "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n");
        server.library.addScript("nonManaThief",
                                 "Name:NonMana Thief\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                 "S:Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Creature.Other | "
                                 "GainsValidAbilities$ Activated.!ManaAbility\n");
        // Kasmina, Enigma Sage: the host gives its loyalty abilities to each other planeswalker you control.
        server.library.addScript("definedWalker",
                                 "Name:Defined Walker\nManaCost:2\nTypes:Planeswalker Test\nLoyalty:3\n"
                                 "A:AB$ GainLife | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | LifeAmount$ 1\n");
        server.library.addScript(
            "definedHost", "Name:Defined Host\nManaCost:2\nTypes:Planeswalker Test\nLoyalty:3\n"
                           "S:Mode$ Continuous | Affected$ Planeswalker.Other+YouCtrl | EffectZone$ Battlefield | "
                           "GainsAbilitiesOfDefined$ Self | GainsValidAbilities$ Activated.Loyalty\n"
                           "A:AB$ GainLife | Cost$ AddCounter<2/LOYALTY> | Planeswalker$ True | LifeAmount$ 2\n"
                           "A:AB$ GainLife | Cost$ SubCounter<1/LOYALTY> | Planeswalker$ True | LifeAmount$ 3\n"
                           "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n"
                           "A:AB$ GainLife | Cost$ SubCounter<X/LOYALTY> | Planeswalker$ True | LifeAmount$ X\n"
                           "SVar:X:Count$xPaid\n");
        server.library.addScript("graveHost",
                                 "Name:Grave Host\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                 "S:Mode$ Continuous | Affected$ Creature.YouCtrl | EffectZone$ Graveyard | "
                                 "GainsAbilitiesOfDefined$ Self\n"
                                 "A:AB$ GainLife | Cost$ 2 | LifeAmount$ 2\n");
        server.library.addScript("chosenFence", "Name:Chosen Fence\nManaCost:2\nTypes:Artifact\n"
                                                "S:Mode$ Continuous | AffectedDefined$ Self | "
                                                "GainsAbilitiesOfDefined$ ChosenCard\n");
        server.library.addScript("chosenSource", "Name:Chosen Source\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                                 "A:AB$ GainLife | Cost$ T | LifeAmount$ 1\n");
        // CR 605.1a: a Mana line that targets is no mana ability, gained or not.
        server.library.addScript("aimSource", "Name:Aim Source\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                              "A:AB$ Mana | Cost$ T | ValidTgts$ Player | Produced$ G\n");
        server.library.addScript("aimThief",
                                 "Name:Aim Thief\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                 "S:Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Creature.Other | "
                                 "GainsValidAbilities$ Activated\n");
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p player's zone @p to (the battlefield unless
    /// named), outside any command.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                          Response::RespOk);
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
};

TEST_F(GainsAbilitiesOfTest, GainsValidAbilitiesKeepsOnlyLoyalty)
{
    startGame();
    put(players[0], "Loyal Source");
    Server_Card *thief = put(players[0], "Loyal Thief");
    ASSERT_NE(thief, nullptr);
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, thief);
    ASSERT_EQ(gained.size(), 1);
    EXPECT_EQ(gained[0].line.param("Planeswalker"), "True");
    EXPECT_EQ(gained[0].svar, "#0");
}

TEST_F(GainsAbilitiesOfTest, GainsValidAbilitiesKeepsNonManaAbilities)
{
    startGame();
    put(players[0], "Mana Source");
    Server_Card *thief = put(players[0], "NonMana Thief");
    ASSERT_NE(thief, nullptr);
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, thief);
    ASSERT_EQ(gained.size(), 1);
    EXPECT_EQ(gained[0].line.api, "GainLife");
}

TEST_F(GainsAbilitiesOfTest, AGainedTargetingManaLineIsNotAManaAbility)
{
    startGame();
    put(players[0], "Aim Source");
    Server_Card *thief = put(players[0], "Aim Thief");
    ASSERT_NE(thief, nullptr);
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, thief);
    ASSERT_EQ(gained.size(), 1);
    EXPECT_FALSE(rules::isManaAbility(*gained[0].face, gained[0].line));
}

TEST_F(GainsAbilitiesOfTest, GainsAbilitiesOfDefinedSelfReadsTheStaticsSource)
{
    startGame();
    Server_Card *walker = put(players[0], "Defined Walker");
    Server_Card *host = put(players[0], "Defined Host");
    ASSERT_NE(walker, nullptr);
    ASSERT_NE(host, nullptr);
    // #2057: the other planeswalker gains the host's loyalty abilities (not its mana-cost one); the host, which
    // Planeswalker.Other leaves out, gains nothing from itself.
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, walker);
    ASSERT_EQ(gained.size(), 3);
    for (const GainedAbility &ability : gained) {
        EXPECT_EQ(ability.face->name, "Defined Host");
        EXPECT_EQ(ability.grantor, host);
        EXPECT_EQ(ability.line.param("Planeswalker"), "True");
    }
    EXPECT_TRUE(gainedAbilitiesOf(game, server.library, host).isEmpty());
}

TEST_F(GainsAbilitiesOfTest, GainsAbilitiesOfDefinedSelfReadsASourceOffTheBattlefield)
{
    // #2057: Self is the static's source wherever it is hosted, not only in GainsAbilitiesOfZones$ (the battlefield).
    // No Forge card has this today (Kasmina's static is EffectZone$ Battlefield); the walk allows it, so it is read.
    startGame();
    Server_Card *creature = put(players[0], "Chosen Source");
    Server_Card *host = put(players[0], "Grave Host", ZoneNames::GRAVE);
    ASSERT_NE(creature, nullptr);
    ASSERT_NE(host, nullptr);
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, creature);
    ASSERT_EQ(gained.size(), 1);
    EXPECT_EQ(gained[0].face->name, "Grave Host");
    EXPECT_EQ(gained[0].line.param("LifeAmount"), "2");
}

// #2057: a gained loyalty ability is activated like a printed one, and shares its one activation a turn (CR 606.3).
int loyaltyOf(const Server_Card *card)
{
    return card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
}

/// The key of the gained loyalty ability printed as the host's @p svar (`#0`: the `+2`, `#3`: the `-X`) on @p walker.
std::string gainedKey(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const Server_Card *walker,
                      const char *svar = "#0")
{
    for (const GainedAbility &ability : gainedAbilitiesOf(game, library, walker)) {
        if (ability.svar == QLatin1String(svar)) {
            return ability.key.toStdString();
        }
    }
    return {};
}

TEST_F(GainsAbilitiesOfTest, GainedLoyaltyAbilityIsOfferedAndPaysLoyalty)
{
    startGame();
    Server_Card *walker = put(players[0], "Defined Walker");
    put(players[0], "Defined Host");
    GameEventStorage enter;
    game->applyEnterReplacements(enter);
    ASSERT_EQ(loyaltyOf(walker), 3);
    const std::string key = gainedKey(game, server.library, walker);
    ASSERT_FALSE(key.empty());
    bool offered = false;
    for (const GrantedActivatedAbility &granted : grantedAbilitiesOf(game, server.library, walker)) {
        offered |= granted.key.toStdString() == key;
    }
    EXPECT_TRUE(offered);
    Command_ActivateAbility cmd;
    cmd.set_card_id(walker->getId());
    cmd.set_ability_key(key);
    cmd.set_pay_cost(true);
    ResponseContainer response(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, response, ges), Response::RespOk);
    EXPECT_EQ(loyaltyOf(walker), 5);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(GainsAbilitiesOfTest, GainedMinusXLoyaltyAbilityPaysTheChosenX)
{
    // Kasmina's -X: the X sent with the activation is the number of loyalty counters paid.
    startGame();
    Server_Card *walker = put(players[0], "Defined Walker");
    put(players[0], "Defined Host");
    GameEventStorage enter;
    game->applyEnterReplacements(enter);
    ASSERT_EQ(loyaltyOf(walker), 3);
    const std::string key = gainedKey(game, server.library, walker, "#3");
    ASSERT_FALSE(key.empty());
    Command_ActivateAbility cmd;
    cmd.set_card_id(walker->getId());
    cmd.set_ability_key(key);
    cmd.set_pay_cost(true);
    cmd.set_x(2);
    ResponseContainer response(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, response, ges), Response::RespOk);
    EXPECT_EQ(loyaltyOf(walker), 1);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    EXPECT_EQ(stack[0]->getXPaid(), 2);
}

TEST_F(GainsAbilitiesOfTest, GainedLoyaltyAbilityAfterAPrintedOneIsRefused)
{
    startGame();
    Server_Card *walker = put(players[0], "Defined Walker");
    put(players[0], "Defined Host");
    GameEventStorage enter;
    game->applyEnterReplacements(enter);
    ResponseContainer response(0);
    Command_ActivateAbility printed;
    printed.set_card_id(walker->getId());
    printed.set_ability_index(0);
    printed.set_pay_cost(true);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(printed, response, ges), Response::RespOk);
    ASSERT_EQ(loyaltyOf(walker), 4);
    Command_ActivateAbility gained;
    gained.set_card_id(walker->getId());
    gained.set_ability_key(gainedKey(game, server.library, walker));
    gained.set_pay_cost(true);
    GameEventStorage ges2;
    EXPECT_NE(players[0]->cmdActivateAbility(gained, response, ges2), Response::RespOk);
    EXPECT_EQ(loyaltyOf(walker), 4);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(GainsAbilitiesOfTest, PrintedLoyaltyAbilityAfterAGainedOneIsRefused)
{
    startGame();
    Server_Card *walker = put(players[0], "Defined Walker");
    put(players[0], "Defined Host");
    GameEventStorage enter;
    game->applyEnterReplacements(enter);
    ResponseContainer response(0);
    Command_ActivateAbility gained;
    gained.set_card_id(walker->getId());
    gained.set_ability_key(gainedKey(game, server.library, walker));
    gained.set_pay_cost(true);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(gained, response, ges), Response::RespOk);
    ASSERT_EQ(loyaltyOf(walker), 5);
    Command_ActivateAbility printed;
    printed.set_card_id(walker->getId());
    printed.set_ability_index(0);
    printed.set_pay_cost(true);
    GameEventStorage ges2;
    EXPECT_NE(players[0]->cmdActivateAbility(printed, response, ges2), Response::RespOk);
    EXPECT_EQ(loyaltyOf(walker), 5);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(GainsAbilitiesOfTest, GainsAbilitiesOfDefinedChosenCardReadsTheChosenCardsAbilities)
{
    startGame();
    Server_Card *fence = put(players[0], "Chosen Fence");
    Server_Card *chosen = put(players[0], "Chosen Source");
    ASSERT_NE(fence, nullptr);
    ASSERT_NE(chosen, nullptr);
    EXPECT_TRUE(gainedAbilitiesOf(game, server.library, fence).isEmpty());
    fence->setChosenCards({chosen});
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, fence);
    ASSERT_EQ(gained.size(), 1);
    EXPECT_EQ(gained[0].line.api, "GainLife");
    EXPECT_EQ(gained[0].face->name, "Chosen Source");
}

} // namespace
