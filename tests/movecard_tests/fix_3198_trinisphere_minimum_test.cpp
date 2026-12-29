/** @file fix_3198_trinisphere_minimum_test.cpp
 *  @brief #3198: Trinisphere's minimum of three is for spells only, and what pays for a spell (Delve, Improvise,
 * Convoke) pays part of that minimum. The real scripts without their descriptions, through real commands.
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"trinisphere",
     "Name:Trinisphere\n"
     "ManaCost:3\n"
     "Types:Artifact\n"
     "S:Mode$ SetCost | ValidCard$ Card | Type$ Spell | Amount$ 3 | RaiseTo$ True | IsPresent$ Card.Self+untapped\n"},
    {"treasure_cruise", "Name:Treasure Cruise\n"
                        "ManaCost:7 U\n"
                        "Types:Sorcery\n"
                        "K:Delve\n"
                        "A:SP$ Draw | NumCards$ 3\n"},
    {"metallic_rebuke",
     "Name:Metallic Rebuke\n"
     "ManaCost:2 U\n"
     "Types:Instant\n"
     "K:Improvise\n"
     "A:SP$ Counter | TargetType$ Spell | TgtPrompt$ Select target spell | ValidTgts$ Card | UnlessCost$ 3\n"},
    {"gather_courage", "Name:Gather Courage\n"
                       "ManaCost:G\n"
                       "Types:Instant\n"
                       "K:Convoke\n"
                       "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +2\n"},
    {"ancient_grudge", "Name:Ancient Grudge\n"
                       "ManaCost:1 R\n"
                       "Types:Instant\n"
                       "K:Flashback:G\n"
                       "A:SP$ Destroy | ValidTgts$ Artifact\n"},
    {"gut_shot", "Name:Gut Shot\n"
                 "ManaCost:RP\n"
                 "Types:Instant\n"
                 "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | AIPhyrexianPayment$ OnFatalDamage.1\n"},
    {"beseech_the_queen",
     "Name:Beseech the Queen\n"
     "ManaCost:2B 2B 2B\n"
     "Types:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card.cmcLEX | ChangeNum$ 1\n"
     "SVar:X:Count$Valid Land.YouCtrl\n"},
    {"bonesplitter", "Name:Bonesplitter\n"
                     "ManaCost:1\n"
                     "Types:Artifact Equipment\n"
                     "K:Equip:1\n"
                     "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 2\n"},
    {"lightning_bolt", "Name:Lightning Bolt\n"
                       "ManaCost:R\n"
                       "Types:Instant\n"
                       "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"isamaru_hound_of_konda", "Name:Isamaru, Hound of Konda\n"
                               "ManaCost:W\n"
                               "Types:Legendary Creature Dog\n"
                               "PT:2/2\n"},
    {"inspiring_statuary",
     "Name:Inspiring Statuary\n"
     "ManaCost:3\n"
     "Types:Artifact\n"
     "S:Mode$ Continuous | Affected$ Card.nonArtifact+YouCtrl+wasCast | AffectedZone$ Stack | AddKeyword$ Improvise\n"},
    {"arcums_astrolabe",
     "Name:Arcum's Astrolabe\nManaCost:S\nTypes:Snow Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw\n"
     "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"
     "A:AB$ Mana | Cost$ 1 T | Produced$ Any\n"},
    {"teval_arbiter_of_virtue",
     "Name:Teval, Arbiter of Virtue\nManaCost:2 B G U\n"
     "Types:Legendary Creature Spirit Dragon\nPT:6/6\n"
     "K:Flying\nK:Lifelink\n"
     "S:Mode$ Continuous | Affected$ Card.YouCtrl+wasCast | AffectedZone$ Stack | AddKeyword$ Delve\n"
     "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigLoseLife\n"
     "SVar:TrigLoseLife:DB$ LoseLife | Defined$ You | LifeAmount$ X\n"
     "SVar:X:TriggeredSpellAbility$CardManaCostLKI\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Made up: no real card gives an unconditional free cast from a zone the server prices.
    {"crypt", "Name:Test Crypt\nManaCost:4\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayWithoutManaCost$ True | "
              "AffectedZone$ Graveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.setBannerCard(CardRef{"Isamaru, Hound of Konda"});
    deck.addCard("Isamaru, Hound of Konda", "main");
    for (const char *name : {"Trinisphere", "Treasure Cruise", "Metallic Rebuke", "Gather Courage", "Ancient Grudge",
                             "Gut Shot", "Beseech the Queen", "Bonesplitter", "Lightning Bolt", "Inspiring Statuary",
                             "Arcum's Astrolabe", "Teval, Arbiter of Virtue", "Test Crypt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        for (const char *name : {"Island", "Mountain", "Swamp", "Test Bear"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TrinisphereTest : public ::testing::Test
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
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = true,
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
        ASSERT_EQ(game->getActivePlayer(), 0);
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(3); // main phase, for the sorceries
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(
            from->getName() == ZoneNames::DECK ? int(from->getCards().indexOf(card)) : card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        if (from->getName() != QLatin1String(ZoneNames::STACK) && qstrcmp(toZone, ZoneNames::STACK) == 0) {
            cmd->set_intent(Command_MoveCard::INTENT_CAST);
        }
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << "the card did not move";
        return nullptr;
    }

    /// Moves the first card called @p name from @p player's library.
    static Server_Card *put(Server_Player *player, const QString &name, const char *toZone)
    {
        for (Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            if (card->getName() == name) {
                return move(player, card, toZone);
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }

    static QList<int> putSeveral(Server_Player *player, int count, const QString &name, const char *toZone)
    {
        QList<int> ids;
        for (int i = 0; i < count; ++i) {
            const Server_Card *card = put(player, name, toZone);
            ids.append(card ? card->getId() : -1);
        }
        return ids;
    }

    static void tap(Server_Player *player, const Server_Card *card, bool tapped = true)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Pays for @p spell with the lands @p lands and the picks @p picks (exiled, or tapped for improvise or convoke).
    static Response_PayCost pay(const Server_Card *spell,
                                const QList<int> &lands,
                                const QList<int> &picks,
                                int life = 0,
                                const ServerInfo_ManaPool *payment = nullptr,
                                bool preview = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PayCost::ext);
        cmd->set_card_id(spell ? spell->getId() : -1);
        cmd->set_preview(preview);
        if (payment) {
            cmd->mutable_payment()->CopyFrom(*payment);
            cmd->set_life(life);
        }
        for (const int id : lands) {
            cmd->add_sources()->set_card_id(id);
        }
        for (const int id : picks) {
            auto *source = cmd->add_sources();
            source->set_card_id(id);
            source->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        spell->getZone()->getPlayer()->processGameCommand(command, rc, ges);
        const auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? *response : Response_PayCost();
    }

    static std::string issuesOf(const Response_PayCost &response)
    {
        std::string all;
        for (const std::string &issue : response.issues()) {
            all += (all.empty() ? "" : "; ") + issue;
        }
        return all;
    }

    static std::string priced(const Server_Card *spell)
    {
        return spell ? pay(spell, {}, {}, 0, nullptr, true).cost() : std::string("not there");
    }

    /// Activates the first ability of @p card and returns what is on the stack for it.
    static Server_Card *activate(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        EXPECT_EQ(send(player, command), Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }
};

TEST_F(TrinisphereTest, OnlySpellsCostAtLeastThreeAndOnlyWhileItIsUntapped)
{
    Server_Card *sphere = put(players[1], "Trinisphere", ZoneNames::TABLE);
    Server_Card *equipment = put(players[0], "Bonesplitter", ZoneNames::TABLE);
    Server_Card *bolt = put(players[0], "Lightning Bolt", ZoneNames::STACK);
    ASSERT_TRUE(sphere && equipment && bolt);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    EXPECT_EQ(priced(bolt), "2 R");
    Server_Card *equip = activate(players[0], equipment);
    ASSERT_NE(equip, nullptr);
    ASSERT_TRUE(equip->isOfferedAbility());
    EXPECT_EQ(priced(equip), "1");
    EXPECT_TRUE(pay(equip, putSeveral(players[0], 1, "Island", ZoneNames::TABLE), {}).paid());
    tap(players[1], sphere);
    EXPECT_EQ(priced(bolt), "R");
}

TEST_F(TrinisphereTest, DelvePaysPartOfTheMinimum)
{
    ASSERT_NE(put(players[1], "Trinisphere", ZoneNames::TABLE), nullptr);
    Server_Card *cruise = put(players[0], "Treasure Cruise", ZoneNames::STACK);
    const QList<int> grave = putSeveral(players[0], 7, "Test Bear", ZoneNames::GRAVE);
    const QList<int> land = putSeveral(players[0], 1, "Island", ZoneNames::TABLE);
    // Four exiled leave {3}{U}, well over the minimum; seven leave only {U}.
    EXPECT_EQ(pay(cruise, {}, grave.mid(0, 4), 0, nullptr, true).cost(), "3 U");
    const Response_PayCost paid = pay(cruise, land, grave);
    EXPECT_TRUE(paid.paid()) << paid.DebugString();
    EXPECT_EQ(paid.cost(), "U");
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 7);
}

/// Trinisphere may be tapped for Improvise itself: the cost is already set by then.
TEST_F(TrinisphereTest, ImprovisePaysPartOfTheMinimum)
{
    Server_Card *sphere = put(players[0], "Trinisphere", ZoneNames::TABLE);
    Server_Card *equipment = put(players[0], "Bonesplitter", ZoneNames::TABLE);
    Server_Card *rebuke = put(players[0], "Metallic Rebuke", ZoneNames::STACK);
    ASSERT_TRUE(sphere && equipment && rebuke);
    const QList<int> land = putSeveral(players[0], 1, "Island", ZoneNames::TABLE);
    const Response_PayCost paid = pay(rebuke, land, {sphere->getId(), equipment->getId()});
    EXPECT_TRUE(paid.paid()) << paid.DebugString();
    EXPECT_EQ(paid.cost(), "U");
    EXPECT_TRUE(sphere->getTapped());
}

TEST_F(TrinisphereTest, ConvokePaysPartOfTheMinimum)
{
    ASSERT_NE(put(players[1], "Trinisphere", ZoneNames::TABLE), nullptr);
    Server_Card *courage = put(players[0], "Gather Courage", ZoneNames::STACK);
    const QList<int> bears = putSeveral(players[0], 3, "Test Bear", ZoneNames::TABLE);
    EXPECT_FALSE(pay(courage, {}, bears.mid(0, 2)).paid());
    const Response_PayCost paid = pay(courage, {}, bears);
    EXPECT_TRUE(paid.paid()) << paid.DebugString();
    EXPECT_EQ(paid.cost(), "2 G");
}

TEST_F(TrinisphereTest, FlashbackAndFreeCastsCostThreeToo)
{
    ASSERT_NE(put(players[1], "Trinisphere", ZoneNames::TABLE), nullptr);
    Server_Card *grudge = put(players[0], "Ancient Grudge", ZoneNames::GRAVE);
    grudge = move(players[0], grudge, ZoneNames::STACK);
    EXPECT_EQ(priced(grudge), "2 G"); // flashback {G}
    ASSERT_NE(move(players[0], grudge, ZoneNames::EXILE), nullptr);
    ASSERT_NE(put(players[0], "Test Crypt", ZoneNames::TABLE), nullptr);
    Server_Card *cruise = put(players[0], "Treasure Cruise", ZoneNames::GRAVE);
    const QList<int> grave = putSeveral(players[0], 2, "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = move(players[0], cruise, ZoneNames::STACK);
    EXPECT_EQ(priced(spell), "3"); // without paying its mana cost
    const Response_PayCost paid = pay(spell, putSeveral(players[0], 1, "Swamp", ZoneNames::TABLE), grave);
    EXPECT_TRUE(paid.paid()) << paid.DebugString();
    EXPECT_EQ(paid.cost(), "1");
}

/// The minimum counts mana: life paid for {R/P} isn't mana, and {2/B} paid with {B} is one.
TEST_F(TrinisphereTest, PhyrexianAndHybridCostsMeetTheMinimumInMana)
{
    ASSERT_NE(put(players[1], "Trinisphere", ZoneNames::TABLE), nullptr);
    const QList<int> islands = putSeveral(players[0], 3, "Island", ZoneNames::TABLE);
    const QList<int> swamps = putSeveral(players[0], 3, "Swamp", ZoneNames::TABLE);
    ServerInfo_ManaPool two;
    two.set_u(2);
    ServerInfo_ManaPool three;
    three.set_u(3);
    ServerInfo_ManaPool black;
    black.set_b(3);
    // A payment the player spells out is taken as sent; what is wrong with it comes back as an issue.
    Server_Card *shot = put(players[0], "Gut Shot", ZoneNames::STACK);
    const Response_PayCost tooLittle = pay(shot, islands.mid(0, 2), {}, 2, &two, true);
    ASSERT_EQ(tooLittle.issues_size(), 1) << tooLittle.DebugString();
    EXPECT_EQ(tooLittle.issues(0), "underpaid: pays 2 mana, cost is 3");
    const Response_PayCost paid = pay(shot, islands, {}, 2, &three);
    EXPECT_TRUE(paid.paid()) << paid.DebugString();
    EXPECT_EQ(paid.issues_size(), 0) << paid.DebugString();
    ASSERT_NE(move(players[0], shot, ZoneNames::GRAVE), nullptr);
    Server_Card *beseech = put(players[0], "Beseech the Queen", ZoneNames::STACK);
    const Response_PayCost hybrid = pay(beseech, swamps, {}, 0, &black);
    EXPECT_TRUE(hybrid.paid()) << hybrid.DebugString();
    EXPECT_EQ(hybrid.issues_size(), 0) << hybrid.DebugString();
}

/// How the symbols are paid decides how much generic mana is left for artifacts to pay: life for {R/P} leaves three
/// under the minimum, {R} only two, and {2/B} paid with two leaves those two.
TEST_F(TrinisphereTest, ImproviseFollowsHowPhyrexianAndHybridSymbolsArePaid)
{
    Server_Card *sphere = put(players[0], "Trinisphere", ZoneNames::TABLE);
    Server_Card *statuary = put(players[0], "Inspiring Statuary", ZoneNames::TABLE);
    Server_Card *equipment = put(players[0], "Bonesplitter", ZoneNames::TABLE);
    ASSERT_TRUE(sphere && statuary && equipment);
    const QList<int> artifacts = {sphere->getId(), statuary->getId(), equipment->getId()};
    const QList<int> mountain = putSeveral(players[0], 1, "Mountain", ZoneNames::TABLE);
    const QList<int> swamps = putSeveral(players[0], 3, "Swamp", ZoneNames::TABLE);
    ServerInfo_ManaPool none;
    none.set_r(0);
    ServerInfo_ManaPool red;
    red.set_r(1);
    ServerInfo_ManaPool black;
    black.set_b(3);

    Server_Card *shot = put(players[0], "Gut Shot", ZoneNames::STACK);
    const Response_PayCost withRed = pay(shot, mountain, artifacts.mid(0, 2), 0, &red, true);
    EXPECT_EQ(issuesOf(withRed), "2 object(s) pay {1} each");
    const Response_PayCost overpaid = pay(shot, mountain, artifacts, 0, &red, true);
    EXPECT_NE(issuesOf(overpaid).find("overpaid"), std::string::npos) << overpaid.DebugString();
    const Response_PayCost withLife = pay(shot, {}, artifacts, 2, &none);
    EXPECT_TRUE(withLife.paid()) << withLife.DebugString();
    EXPECT_EQ(issuesOf(withLife), "3 object(s) pay {1} each");
    ASSERT_NE(move(players[0], shot, ZoneNames::GRAVE), nullptr);

    for (const int id : artifacts) {
        tap(players[0], zone(players[0], ZoneNames::TABLE)->getCard(id), false);
    }
    // Two artifacts pay one {2/B}, and {B}{B} the others: two mana, and the total was four.
    Server_Card *beseech = put(players[0], "Beseech the Queen", ZoneNames::STACK);
    black.set_b(2);
    const Response_PayCost hybrid = pay(beseech, swamps.mid(0, 2), artifacts.mid(0, 2), 0, &black);
    EXPECT_TRUE(hybrid.paid()) << hybrid.DebugString();
    EXPECT_EQ(issuesOf(hybrid), "2 object(s) pay {1} each");
}

/// {S} isn't generic mana, so Delve can't pay it, with or without a minimum.
TEST_F(TrinisphereTest, DelveNeverPaysASnowSymbol)
{
    ASSERT_NE(put(players[0], "Teval, Arbiter of Virtue", ZoneNames::TABLE), nullptr);
    Server_Card *astrolabe = put(players[0], "Arcum's Astrolabe", ZoneNames::STACK);
    const QList<int> grave = putSeveral(players[0], 3, "Test Bear", ZoneNames::GRAVE);
    EXPECT_NE(issuesOf(pay(astrolabe, {}, grave.mid(0, 1), 0, nullptr, true)).find("0 generic left"),
              std::string::npos);
    ASSERT_NE(put(players[1], "Trinisphere", ZoneNames::TABLE), nullptr);
    EXPECT_NE(issuesOf(pay(astrolabe, {}, grave, 0, nullptr, true)).find("2 generic left"), std::string::npos);
    EXPECT_EQ(pay(astrolabe, {}, grave.mid(0, 2), 0, nullptr, true).cost(), "S");
}

/// Commander tax is in the total before the minimum, and Improvise can't pay more than that total's generic mana.
TEST_F(TrinisphereTest, CommanderTaxCountsTowardTheMinimum)
{
    Server_Card *sphere = put(players[0], "Trinisphere", ZoneNames::TABLE);
    Server_Card *statuary = put(players[0], "Inspiring Statuary", ZoneNames::TABLE);
    Server_Card *equipment = put(players[0], "Bonesplitter", ZoneNames::TABLE);
    ASSERT_TRUE(sphere && statuary && equipment);
    ASSERT_EQ(zone(players[0], ZoneNames::COMMAND)->getCards().size(), 1);
    Server_Card *dog = zone(players[0], ZoneNames::COMMAND)->getCards().first();
    dog = move(players[0], dog, ZoneNames::STACK);
    EXPECT_EQ(priced(dog), "2 W"); // {W}, no tax yet
    dog = move(players[0], move(players[0], dog, ZoneNames::COMMAND), ZoneNames::STACK);
    const Response_PayCost taxed = pay(dog, {}, {}, 0, nullptr, true);
    EXPECT_EQ(taxed.commander_tax(), 2);
    EXPECT_EQ(taxed.cost(), "W 2"); // {W} and {2} tax are three already
    const QList<int> artifacts = {sphere->getId(), statuary->getId(), equipment->getId()};
    EXPECT_EQ(pay(dog, {}, artifacts.mid(0, 2), 0, nullptr, true).cost(), "W");
    const Response_PayCost tooMany = pay(dog, {}, artifacts, 0, nullptr, true);
    ASSERT_GE(tooMany.issues_size(), 1);
    EXPECT_NE(tooMany.issues(tooMany.issues_size() - 1).find("2 generic left"), std::string::npos)
        << tooMany.DebugString();
}

} // namespace
