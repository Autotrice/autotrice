/** @file intelligent_grid_grouping_test.cpp
 *  @brief Tests for intelligent battlefield grid grouping on entry (issue #3101):
 *         non-token creatures and row-1 permanents never auto-stack, identical tokens stack (even under anthems),
 *         non-creature lands stack by effective tap-mana color signature (with Commander color-identity projection),
 *         and manual drops, undo, automation-off, and Aura/Equipment attachments all keep working.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_eval_cache.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kCardScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"},
    {"enchant", "Name:Test Enchant\nManaCost:1 W\nTypes:Enchantment\n"},
    {"anthem", "Name:Test Anthem\nManaCost:1 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"soldierspell", "Name:Test Soldier Spell\nManaCost:3 W\nTypes:Sorcery\n"
                     "A:SP$ Token | TokenAmount$ 4 | TokenScript$ w_1_1_soldier | TokenOwner$ You\n"},
    {"bigsoldierspell", "Name:Test Big Soldier Spell\nManaCost:2 W\nTypes:Sorcery\n"
                        "A:SP$ Token | TokenAmount$ 1 | TokenScript$ w_2_2_soldier_vig | TokenOwner$ You\n"},
    {"treasurespell", "Name:Test Treasure Spell\nManaCost:2 R\nTypes:Sorcery\n"
                      "A:SP$ Token | TokenAmount$ 4 | TokenScript$ c_a_treasure_sac | TokenOwner$ You\n"},
    {"foodspell", "Name:Test Food Spell\nManaCost:G\nTypes:Sorcery\n"
                  "A:SP$ Token | TokenAmount$ 1 | TokenScript$ c_a_food_sac | TokenOwner$ You\n"},
    {"copyspell", "Name:Test Copy Spell\nManaCost:3 U\nTypes:Sorcery\n"
                  "A:SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ 4 | TgtPrompt$ Choose a creature\n"},
    {"copyoneonespell", "Name:Test Copy OneOne Spell\nManaCost:2 U\nTypes:Sorcery\n"
                        "A:SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ 2 | SetPower$ 1 | SetToughness$ 1 | "
                        "TgtPrompt$ Choose a creature\n"},
    {"aura", "Name:Test Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | Affected$ Creature.EnchantedBy | AddPower$ 1 | AddToughness$ 1\n"},
    {"manifest", "Name:Test Manifest\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Manifest | Defined$ You\n"},
    {"ugcmdr", "Name:Test UG Cmdr\nManaCost:G U\nTypes:Legendary Creature Elf\nPT:2/2\n"},
    {"wugcmdr", "Name:Test WUG Cmdr\nManaCost:W U G\nTypes:Legendary Creature Wizard\nPT:2/3\n"},
    {"ccmdr", "Name:Test C Cmdr\nManaCost:3\nTypes:Legendary Creature Construct\nPT:3/3\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"snowforest", "Name:Test Snow Forest\nTypes:Basic Snow Land Forest\n"},
    {"monogland", "Name:Test MonoG Land\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"island", "Name:Test Island\nTypes:Basic Land Island\n"},
    {"mountain", "Name:Test Mountain\nTypes:Basic Land Mountain\n"},
    {"swamp", "Name:Test Swamp\nTypes:Basic Land Swamp\n"},
    {"ugdual", "Name:Test UG Dual\nTypes:Land Forest Island\n"},
    {"bgdual", "Name:Test BG Dual\nTypes:Land Swamp Forest\n"},
    {"ugcheck", "Name:Test UG Check\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo U G\n"},
    {"ugpain", "Name:Test UG Pain\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
               "A:AB$ Mana | Cost$ T PayLife<1> | Produced$ Combo U G\n"},
    {"anypain", "Name:Test Any Pain\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Any\n"
                "T:Mode$ Taps | ValidCard$ Card.Self | Execute$ TrigDmg\n"
                "SVar:TrigDmg:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"},
    {"anyconf", "Name:Test Any Confluence\nTypes:Land\nA:AB$ Mana | Cost$ T PayLife<1> | Produced$ Any\n"},
    {"cmdtower", "Name:Test Cmd Tower\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo ColorIdentity\n"},
    {"wastes", "Name:Test Wastes\nTypes:Basic Land Wastes\nA:AB$ Mana | Cost$ T | Produced$ C\n"},
    {"reliquary", "Name:Test Reliquary\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"},
    {"doublec", "Name:Test Double C\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"paidfilter", "Name:Test Paid Filter\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
                   "A:AB$ Mana | Cost$ 5 T | Produced$ Combo W U B R G\n"},
    {"signetland", "Name:Test Signet Land\nTypes:Land\nA:AB$ Mana | Cost$ 1 T | Produced$ W U\n"},
    {"wudual", "Name:Test WU Dual\nTypes:Land Plains Island\n"},
    {"fetchland",
     "Name:Test Fetch Land\nTypes:Land\n"
     "A:AB$ ChangeZone | Cost$ T PayLife<1> Sac<1/CARDNAME> | Origin$ Library | Destination$ Battlefield | "
     "ChangeType$ Land.Island,Land.Swamp\n"},
    {"mazeland", "Name:Test Maze Land\nTypes:Land\nA:AB$ Untap | Cost$ T | ValidTgts$ Creature.attacking\n"},
    {"bloodmoon", "Name:Test Blood Moon\nManaCost:2 R\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Land.nonBasic | AddType$ Mountain | RemoveLandTypes$ True\n"},
    {"urborg", "Name:Test Urborg\nTypes:Legendary Land\n"
               "S:Mode$ Continuous | Affected$ Land | AddType$ Swamp\n"},
    {"thriving", "Name:Test Thriving\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo G Chosen\n"},
    {"mdfc", "Name:Test MDFC Front\nManaCost:2 U\nTypes:Instant\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1\n"
             "ALTERNATE\nName:Test MDFC Back\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"searchland", "Name:Test Search Land\nManaCost:1 G\nTypes:Sorcery\n"
                   "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land | "
                   "ChangeNum$ 1\n"},
};

const char *kTokenScripts[][2] = {
    {"w_1_1_soldier", "Name:Soldier Token\nColors:white\nTypes:Creature Soldier\nPT:1/1\n"},
    {"w_2_2_soldier_vig", "Name:Soldier Token\nColors:white\nTypes:Creature Soldier\nPT:2/2\nK:Vigilance\n"},
    {"c_a_treasure_sac", "Name:Treasure Token\nColors:colorless\nTypes:Artifact Treasure\n"
                         "A:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ Any\n"},
    {"c_a_food_sac", "Name:Food Token\nColors:colorless\nTypes:Artifact Food\n"
                     "A:AB$ GainLife | Cost$ 2 T Sac<1/CARDNAME> | LifeAmount$ 3\n"},
    {"c_l_green_tok", "Name:Green Land Token\nColors:colorless\nTypes:Land Forest\n"},
};

std::string makeDeck(const QString &commanderName = QString())
{
    DeckList deck;
    if (!commanderName.isEmpty()) {
        deck.addCard(commanderName, "main")->setCommander(true);
    }
    const char *singles[] = {
        "Test Elf",
        "Test Relic",
        "Test Enchant",
        "Test Anthem",
        "Test Soldier Spell",
        "Test Big Soldier Spell",
        "Test Treasure Spell",
        "Test Food Spell",
        "Test Copy Spell",
        "Test Copy OneOne Spell",
        "Test Aura",
        "Test Manifest",
        "Test Snow Forest",
        "Test MonoG Land",
        "Test Island",
        "Test Mountain",
        "Test Swamp",
        "Test UG Check",
        "Test BG Dual",
        "Test UG Pain",
        "Test Any Pain",
        "Test Any Confluence",
        "Test Cmd Tower",
        "Test Wastes",
        "Test Reliquary",
        "Test Double C",
        "Test Paid Filter",
        "Test Signet Land",
        "Test WU Dual",
        "Test Fetch Land",
        "Test Maze Land",
        "Test Blood Moon",
        "Test Urborg",
        "Test Thriving",
        "Test MDFC Front",
        "Test Search Land",
    };
    for (const char *name : singles) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Forest", "main");
        deck.addCard("Test UG Dual", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class IntelligentGridGroupingTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &s : kCardScripts) {
            server.library.addScript(s[0], s[1]);
        }
        for (const auto &t : kTokenScripts) {
            server.library.addTokenScript(t[0], t[1]);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        serverrules::setEvalCacheEnabledForTest(true);
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool commander = false, const QString &p0Commander = QString(), bool automate = true)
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
            cmd.set_deck(makeDeck(i == 0 ? p0Commander : QString()));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *p, const QString &name)
    {
        return p->getZones().value(name);
    }

    static Server_Card *findCard(Server_Player *p, const QString &zoneName, const QString &cardName)
    {
        for (Server_Card *c : zone(p, zoneName)->getCards()) {
            if (c->getName() == cardName) {
                return c;
            }
        }
        return nullptr;
    }

    static Server_Card *moveFromDeck(Server_Player *p,
                                     const QString &name,
                                     const QString &toZone,
                                     int x,
                                     int y,
                                     bool faceDown = false,
                                     const QString &activeFace = QString())
    {
        Server_CardZone *deck = zone(p, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                Server_Card *card = cards[i];
                CardToMove move;
                move.set_card_id(i);
                if (faceDown) {
                    move.set_face_down(true);
                }
                if (!activeFace.isEmpty()) {
                    move.set_active_face(activeFace.toStdString());
                }
                GameEventStorage ges;
                EXPECT_EQ(p->moveCard(ges, deck, {&move}, zone(p, toZone), x, y), Response::RespOk);
                return card;
            }
        }
        ADD_FAILURE() << "Card not found in deck: " << name.toStdString();
        return nullptr;
    }

    static Server_Card *playToTable(Server_Player *p,
                                    const QString &name,
                                    int x,
                                    int y,
                                    bool faceDown = false,
                                    const QString &activeFace = QString())
    {
        return moveFromDeck(p, name, ZoneNames::TABLE, x, y, faceDown, activeFace);
    }

    static Server_Card *castAndResolve(Server_Player *p, const QString &name, Server_Card *target = nullptr)
    {
        Server_Card *spell = moveFromDeck(p, name, ZoneNames::STACK, 0, 0);
        if (!spell) {
            return nullptr;
        }
        if (target) {
            Command_CreateArrow arrowCmd;
            arrowCmd.set_start_player_id(p->getPlayerId());
            arrowCmd.set_start_zone(ZoneNames::STACK);
            arrowCmd.set_start_card_id(spell->getId());
            arrowCmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrowCmd.set_target_zone(target->getZone()->getName().toStdString());
            arrowCmd.set_target_card_id(target->getId());
            ResponseContainer arrowRc(0);
            GameEventStorage arrowGes;
            EXPECT_EQ(p->cmdCreateArrow(arrowCmd, arrowRc, arrowGes), Response::RespOk);
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(p->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        return spell;
    }

    static void undoResolve(Server_Player *p)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdUndoResolve(cmd, rc, ges), Response::RespOk);
    }

    static QList<Server_Card *> tableCardsNamed(Server_Player *p, const QString &name)
    {
        QList<Server_Card *> out;
        for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
            if (c->getName() == name) {
                out.append(c);
            }
        }
        return out;
    }

    static Server_Card *createManualToken(Server_Player *p,
                                          const QString &name,
                                          int x,
                                          int y,
                                          const QString &color = QString(),
                                          const QString &pt = QString(),
                                          const QString &tokenScript = QString(),
                                          bool faceDown = false,
                                          int count = 1,
                                          const QString &types = QString())
    {
        Command_CreateToken cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_name(name.toStdString());
        cmd.set_color(color.toStdString());
        cmd.set_pt(pt.toStdString());
        cmd.set_x(x);
        cmd.set_y(y);
        cmd.set_destroy_on_zone_change(true);
        cmd.set_face_down(faceDown);
        cmd.set_count(count);
        if (!tokenScript.isEmpty()) {
            cmd.set_token_script(tokenScript.toStdString());
        }
        if (!types.isEmpty()) {
            cmd.set_types(types.toStdString());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(p->cmdCreateToken(cmd, rc, ges), Response::RespOk);
        return zone(p, ZoneNames::TABLE)->getCards().last();
    }

    static Response::ResponseCode attach(Server_Player *p, Server_Card *attachment, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(attachment->getId());
        cmd.set_target_player_id(p->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return p->cmdAttachCard(cmd, rc, ges);
    }
};

TEST_F(IntelligentGridGroupingTest, NonTokenCreaturesAndRowOneNeverAutoStack)
{
    startGame();
    Server_Player *p = players[0];

    Server_Card *bear1 = castAndResolve(p, "Test Bear");
    Server_Card *elf = castAndResolve(p, "Test Elf");
    Server_Card *bear2 = castAndResolve(p, "Test Bear");
    ASSERT_NE(bear1, nullptr);
    ASSERT_NE(elf, nullptr);
    ASSERT_NE(bear2, nullptr);
    EXPECT_EQ(bear1->getX(), 0);
    EXPECT_EQ(elf->getX(), 3);
    EXPECT_EQ(bear2->getX(), 6);

    Server_Card *relic = castAndResolve(p, "Test Relic");
    Server_Card *enchant = castAndResolve(p, "Test Enchant");
    ASSERT_NE(relic, nullptr);
    ASSERT_NE(enchant, nullptr);
    EXPECT_EQ(relic->getY(), 1);
    EXPECT_EQ(enchant->getY(), 1);
    EXPECT_EQ(relic->getX(), 0);
    EXPECT_EQ(enchant->getX(), 3);
}

TEST_F(IntelligentGridGroupingTest, IdenticalTokensStackEvenWithAnthemAndDistinguishDifferentTokens)
{
    startGame();
    Server_Player *p = players[0];

    castAndResolve(p, "Test Anthem");
    castAndResolve(p, "Test Soldier Spell");
    const QList<Server_Card *> soldiers = tableCardsNamed(p, "Soldier Token");
    ASSERT_EQ(soldiers.size(), 4);
    EXPECT_EQ(soldiers[0]->getX(), 0);
    EXPECT_EQ(soldiers[1]->getX(), 1);
    EXPECT_EQ(soldiers[2]->getX(), 2);
    EXPECT_EQ(soldiers[3]->getX(), 3);

    // Same display name, different P/T & keyword token script -> separate column.
    castAndResolve(p, "Test Big Soldier Spell");
    const QList<Server_Card *> allSoldiers = tableCardsNamed(p, "Soldier Token");
    ASSERT_EQ(allSoldiers.size(), 5);
    EXPECT_EQ(allSoldiers[4]->getX(), 6);

    // Manual tokens stack when identical and split when color or P/T differs.
    Server_Card *m1 = createManualToken(p, "Cat Token", -1, 0, "w", "1/1", QString(), false, 1, "Creature Cat");
    Server_Card *m2 = createManualToken(p, "Cat Token", -1, 0, "w", "1/1", QString(), false, 1, "Creature Cat");
    Server_Card *m3 = createManualToken(p, "Cat Token", -1, 0, "b", "1/1", QString(), false, 1, "Creature Cat");
    EXPECT_EQ(m1->getX(), 9);
    EXPECT_EQ(m2->getX(), 10);
    EXPECT_EQ(m3->getX(), 12);

    // Artifact tokens stack by kind (Treasure vs Food).
    castAndResolve(p, "Test Treasure Spell");
    const QList<Server_Card *> treasures = tableCardsNamed(p, "Treasure Token");
    ASSERT_EQ(treasures.size(), 4);
    EXPECT_EQ(treasures[0]->getY(), 1);
    EXPECT_EQ(treasures[0]->getX(), 3); // Anthem is at x=0 on row 1
    EXPECT_EQ(treasures[1]->getX(), 4);
    EXPECT_EQ(treasures[2]->getX(), 5);
    EXPECT_EQ(treasures[3]->getX(), 6);

    castAndResolve(p, "Test Food Spell");
    const QList<Server_Card *> foods = tableCardsNamed(p, "Food Token");
    ASSERT_EQ(foods.size(), 1);
    EXPECT_EQ(foods[0]->getX(), 9);
}

TEST_F(IntelligentGridGroupingTest, TokenCopiesStackTogetherSeparateFromOriginalAndCopyMods)
{
    startGame();
    Server_Player *p = players[0];

    Server_Card *bear = playToTable(p, "Test Bear", -1, 0);
    ASSERT_EQ(bear->getX(), 0);

    castAndResolve(p, "Test Copy Spell", bear);
    const QList<Server_Card *> bears = tableCardsNamed(p, "Test Bear");
    ASSERT_EQ(bears.size(), 5); // original + 4 token copies
    EXPECT_EQ(bears[0]->getX(), 0);
    EXPECT_EQ(bears[1]->getX(), 3);
    EXPECT_EQ(bears[2]->getX(), 4);
    EXPECT_EQ(bears[3]->getX(), 5);
    EXPECT_EQ(bears[4]->getX(), 6);

    castAndResolve(p, "Test Copy OneOne Spell", bear);
    const QList<Server_Card *> allBears = tableCardsNamed(p, "Test Bear");
    ASSERT_EQ(allBears.size(), 7);
    EXPECT_EQ(allBears[5]->getX(), 9);
    EXPECT_EQ(allBears[6]->getX(), 10);
}

TEST_F(IntelligentGridGroupingTest, FaceDownAndAttachedPermanentsNeverStackAndAuraAttachesCleanly)
{
    startGame();
    Server_Player *p = players[0];

    Server_Card *fd1 = playToTable(p, "Test Bear", -1, 0, true);
    Server_Card *fd2 = playToTable(p, "Test Bear", -1, 0, true);
    EXPECT_EQ(fd1->getX(), 0);
    EXPECT_EQ(fd2->getX(), 3);

    // Create 3 identical Soldier tokens stacked at x=6,7,8.
    createManualToken(p, "Soldier Token", -1, 0, "w", "1/1", "w_1_1_soldier", false, 3);
    const QList<Server_Card *> soldiers = tableCardsNamed(p, "Soldier Token");
    ASSERT_EQ(soldiers.size(), 3);
    EXPECT_EQ(soldiers[0]->getX(), 6);
    EXPECT_EQ(soldiers[1]->getX(), 7);
    EXPECT_EQ(soldiers[2]->getX(), 8);

    // Resolve an Aura targeting the middle token -> it moves to the table, attaches cleanly, and unstacks the host.
    castAndResolve(p, "Test Aura", soldiers[0]);
    Server_Card *aura = findCard(p, ZoneNames::TABLE, "Test Aura");
    ASSERT_NE(aura, nullptr);
    EXPECT_EQ(aura->getParentCard(), soldiers[0]);
    EXPECT_EQ(aura->getX(), -1);
    EXPECT_NE(soldiers[0]->getX(), soldiers[1]->getX());

    // A new Soldier token must not stack onto the attached host, and instead joins the unattached Soldier column.
    Server_Card *extra = createManualToken(p, "Soldier Token", -1, 0, "w", "1/1", "w_1_1_soldier");
    EXPECT_NE(extra->getX() / 3, soldiers[0]->getX() / 3);
    EXPECT_EQ(extra->getX() / 3, soldiers[1]->getX() / 3);
}

TEST_F(IntelligentGridGroupingTest, LandsGroupByTapManaColorsIncludingDualsAndPainlands)
{
    startGame();
    Server_Player *p = players[0];

    Server_Card *forest = playToTable(p, "Test Forest", -1, 2);
    Server_Card *snow = playToTable(p, "Test Snow Forest", -1, 2);
    Server_Card *monoG = playToTable(p, "Test MonoG Land", -1, 2);
    Server_Card *forest2 = playToTable(p, "Test Forest", -1, 2);
    EXPECT_EQ(forest->getX(), 0);
    EXPECT_EQ(snow->getX(), 1);
    EXPECT_EQ(monoG->getX(), 2);
    EXPECT_EQ(forest2->getX(), 3); // overflow to second green column

    Server_Card *island = playToTable(p, "Test Island", -1, 2);
    EXPECT_EQ(island->getX(), 6);

    Server_Card *ugDual = playToTable(p, "Test UG Dual", -1, 2);
    Server_Card *ugCheck = playToTable(p, "Test UG Check", -1, 2);
    Server_Card *ugPain = playToTable(p, "Test UG Pain", -1, 2);
    EXPECT_EQ(ugDual->getX(), 9);
    EXPECT_EQ(ugCheck->getX(), 10);
    EXPECT_EQ(ugPain->getX(), 11);

    // Non-mana lands never group together.
    Server_Card *fetch = playToTable(p, "Test Fetch Land", -1, 2);
    Server_Card *maze = playToTable(p, "Test Maze Land", -1, 2);
    EXPECT_EQ(fetch->getX(), 12);
    EXPECT_EQ(maze->getX(), 15);
}

TEST_F(IntelligentGridGroupingTest, CommanderColorIdentityProjectsAnyColorLands)
{
    // 2-color UG commander: City of Brass, Command Tower, Mana Confluence, and UG dual all share land:UG.
    startGame(true, "Test UG Cmdr");
    Server_Player *p = players[0];

    Server_Card *city = playToTable(p, "Test Any Pain", -1, 2);
    Server_Card *tower = playToTable(p, "Test Cmd Tower", -1, 2);
    Server_Card *conf = playToTable(p, "Test Any Confluence", -1, 2);
    Server_Card *dual = playToTable(p, "Test UG Dual", -1, 2);
    Server_Card *forest = playToTable(p, "Test Forest", -1, 2);
    EXPECT_EQ(city->getX(), 0);
    EXPECT_EQ(tower->getX(), 1);
    EXPECT_EQ(conf->getX(), 2);
    EXPECT_EQ(dual->getX(), 3);
    EXPECT_EQ(forest->getX(), 6);
}

TEST_F(IntelligentGridGroupingTest, ThreeColorCommanderGroupsAnyColorAndTowerSeparatelyFromDuals)
{
    startGame(true, "Test WUG Cmdr");
    Server_Player *p = players[0];

    Server_Card *city = playToTable(p, "Test Any Pain", -1, 2);
    Server_Card *tower = playToTable(p, "Test Cmd Tower", -1, 2);
    Server_Card *dual1 = playToTable(p, "Test UG Dual", -1, 2);
    Server_Card *dual2 = playToTable(p, "Test UG Check", -1, 2);
    EXPECT_EQ(city->getX(), 0);
    EXPECT_EQ(tower->getX(), 1);
    EXPECT_EQ(dual1->getX(), 3);
    EXPECT_EQ(dual2->getX(), 4);
}

TEST_F(IntelligentGridGroupingTest, ColorlessCommanderDoesNotCollapseAnyColorOrTower)
{
    startGame(true, "Test C Cmdr");
    Server_Player *p = players[0];

    Server_Card *city = playToTable(p, "Test Any Pain", -1, 2);
    Server_Card *tower = playToTable(p, "Test Cmd Tower", -1, 2);
    Server_Card *wastes = playToTable(p, "Test Wastes", -1, 2);
    Server_Card *reliquary = playToTable(p, "Test Reliquary", -1, 2);
    EXPECT_EQ(city->getX(), 0);
    EXPECT_EQ(tower->getX(), 3);
    EXPECT_EQ(wastes->getX(), 6);
    EXPECT_EQ(reliquary->getX(), 7);
}

TEST_F(IntelligentGridGroupingTest, ColorlessAndPaidFilterTiers)
{
    startGame();
    Server_Player *p = players[0];

    Server_Card *wastes = playToTable(p, "Test Wastes", -1, 2);
    Server_Card *reliquary = playToTable(p, "Test Reliquary", -1, 2);
    Server_Card *doubleC = playToTable(p, "Test Double C", -1, 2);
    Server_Card *paidFilter = playToTable(p, "Test Paid Filter", -1, 2);
    EXPECT_EQ(wastes->getX(), 0);
    EXPECT_EQ(reliquary->getX(), 1);
    EXPECT_EQ(doubleC->getX(), 2);
    EXPECT_EQ(paidFilter->getX(), 3); // Tier 1 yields {C}, ignores Tier 2 WUBRG filter

    // Only Tier 2 ({1},{T}: Add {W}{U}) -> groups with WU dual.
    Server_Card *wuDual = playToTable(p, "Test WU Dual", -1, 2);
    Server_Card *signet = playToTable(p, "Test Signet Land", -1, 2);
    EXPECT_EQ(wuDual->getX(), 6);
    EXPECT_EQ(signet->getX(), 7);
}

TEST_F(IntelligentGridGroupingTest, StaticModifiersUnchosenColorMdfcAndMultiCardAutoMove)
{
    startGame();
    Server_Player *p = players[0];

    // Unchosen color land stays separate from Forest until chosen.
    Server_Card *forest = playToTable(p, "Test Forest", -1, 2);
    Server_Card *thriving = playToTable(p, "Test Thriving", -1, 2);
    EXPECT_EQ(forest->getX(), 0);
    EXPECT_EQ(thriving->getX(), 3);

    thriving->setChosenColor(QStringLiteral("Blue"));
    Server_Card *ugDual = playToTable(p, "Test UG Dual", -1, 2);
    EXPECT_EQ(ugDual->getX(), 4);

    // MDFC played on its green land back face groups with Forest.
    Server_Card *mdfc = playToTable(p, "Test MDFC Front", -1, 2, false, QStringLiteral("Test MDFC Back"));
    EXPECT_EQ(mdfc->getX(), 1);

    // Urborg entering onto a board with Swamp groups with Swamp.
    Server_Card *swamp = playToTable(p, "Test Swamp", -1, 2);
    Server_Card *urborg = playToTable(p, "Test Urborg", -1, 2);
    EXPECT_EQ(swamp->getX(), 6);
    EXPECT_EQ(urborg->getX(), 7);

    // Blood Moon and Urborg on the board do NOT scramble other lands' grouping: removable board-wide statics are
    // ignored, so Urborg enters as B (matching Swamp), Mountain stays R, and nonbasic UG dual stays UG.
    playToTable(p, "Test Blood Moon", -1, 1);
    Server_Card *mountain = playToTable(p, "Test Mountain", -1, 2);
    Server_Card *moonDual = playToTable(p, "Test UG Dual", -1, 2);
    EXPECT_EQ(mountain->getX(), 9); // R: not merged with Swamp/Urborg
    EXPECT_EQ(moonDual->getX(), 5); // UG: matches thriving (3) + ugDual (4), unaffected by Blood Moon

    // Multi-card move with x == -1 places each non-token creature in its own column (not x=0,1).
    Server_CardZone *deck = zone(p, ZoneNames::DECK);
    int bearIdx = -1;
    int elfIdx = -1;
    for (int i = 0; i < deck->getCards().size(); ++i) {
        if (bearIdx < 0 && deck->getCards()[i]->getName() == "Test Bear") {
            bearIdx = i;
        } else if (elfIdx < 0 && deck->getCards()[i]->getName() == "Test Elf") {
            elfIdx = i;
        }
    }
    ASSERT_GE(bearIdx, 0);
    ASSERT_GE(elfIdx, 0);
    Server_Card *multiBear = deck->getCards()[bearIdx];
    Server_Card *multiElf = deck->getCards()[elfIdx];
    CardToMove m1;
    m1.set_card_id(bearIdx);
    CardToMove m2;
    m2.set_card_id(elfIdx);
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, deck, {&m1, &m2}, zone(p, ZoneNames::TABLE), -1, 0), Response::RespOk);
    EXPECT_NE(multiBear->getX() / 3, multiElf->getX() / 3);
}

TEST_F(IntelligentGridGroupingTest, BloodMoonDoesNotAffectLandGroupingAndUrborgEntersAsBlack)
{
    startGame();
    Server_Player *p = players[0];

    playToTable(p, "Test Blood Moon", -1, 1);
    Server_Card *swamp = playToTable(p, "Test Swamp", -1, 2);
    Server_Card *urborg = playToTable(p, "Test Urborg", -1, 2);
    Server_Card *mountain = playToTable(p, "Test Mountain", -1, 2);
    Server_Card *ugDual = playToTable(p, "Test UG Dual", -1, 2);
    EXPECT_EQ(swamp->getX(), 0);
    EXPECT_EQ(urborg->getX(), 1);   // Urborg enters as B even under Blood Moon
    EXPECT_EQ(mountain->getX(), 3); // R stays separate
    EXPECT_EQ(ugDual->getX(), 6);   // UG stays separate even under Blood Moon
}

TEST_F(IntelligentGridGroupingTest, OffColorDualDoesNotCollapseInCommander)
{
    startGame(true, "Test UG Cmdr");
    Server_Player *p = players[0];

    Server_Card *forest = playToTable(p, "Test Forest", -1, 2);
    Server_Card *bgDual = playToTable(p, "Test BG Dual", -1, 2);
    Server_Card *city = playToTable(p, "Test Any Pain", -1, 2);
    Server_Card *tower = playToTable(p, "Test Cmd Tower", -1, 2);
    EXPECT_EQ(forest->getX(), 0);
    EXPECT_EQ(bgDual->getX(), 3); // BG must NOT collapse to G under UG commander
    EXPECT_EQ(city->getX(), 6);   // WUBRG projects to UG
    EXPECT_EQ(tower->getX(), 7);  // Command Tower is UG
}

TEST_F(IntelligentGridGroupingTest, TokenLandCopiesResolveViaPrintedFace)
{
    startGame();
    Server_Player *p = players[0];

    Server_Card *forest = playToTable(p, "Test Forest", -1, 2);
    EXPECT_EQ(forest->getX(), 0);

    // Token copy of a land with CopyMods::newName (SetName$).
    {
        GameEventStorage ges;
        CardRulesState::CopyMods renamedMods;
        renamedMods.newName = QStringLiteral("Renamed Forest");
        Server_Card *renamedCopy =
            p->createTokenCard(zone(p, ZoneNames::TABLE), {QStringLiteral("Renamed Forest")}, -1, 2, QString(), true,
                               ges, false, QString(), QString(), AbilityTokenMark(), false, [&](Server_Card *c) {
                                   c->setCopyOf(QStringLiteral("Test Forest"));
                                   c->setCopyMods(renamedMods);
                               });
        ASSERT_NE(renamedCopy, nullptr);
        EXPECT_EQ(renamedCopy->getX(), 1);
    }

    // Token copy of a token land script (CopyMods::copyTokenScript).
    {
        GameEventStorage ges;
        CardRulesState::CopyMods tokMods;
        tokMods.copyTokenScript = QStringLiteral("c_l_green_tok");
        Server_Card *tokCopy =
            p->createTokenCard(zone(p, ZoneNames::TABLE), {QStringLiteral("Green Land Token")}, -1, 2, QString(), true,
                               ges, false, QString(), QString(), AbilityTokenMark(), false, [&](Server_Card *c) {
                                   c->setCopyOf(QStringLiteral("Green Land Token"));
                                   c->setCopyMods(tokMods);
                               });
        ASSERT_NE(tokCopy, nullptr);
        EXPECT_EQ(tokCopy->getX(), 2);
    }

    // Token copy of an MDFC land back face (copyOf names the back face).
    {
        GameEventStorage ges;
        Server_Card *mdfcCopy =
            p->createTokenCard(zone(p, ZoneNames::TABLE), {QStringLiteral("Test MDFC Back")}, -1, 2, QString(), true,
                               ges, false, QString(), QString(), AbilityTokenMark(), false,
                               [&](Server_Card *c) { c->setCopyOf(QStringLiteral("Test MDFC Back")); });
        ASSERT_NE(mdfcCopy, nullptr);
        EXPECT_EQ(mdfcCopy->getX(), 3); // overflows to second green column
    }
}

TEST_F(IntelligentGridGroupingTest, ManualPlacementUndoAutomationOffAndEvalCacheParity)
{
    // Automation off keeps stock same-name stacking and does not group City of Brass with Command Tower.
    startGame(true, "Test UG Cmdr", false);
    Server_Player *p = players[0];
    Server_Card *city = playToTable(p, "Test Any Pain", -1, 2);
    Server_Card *tower = playToTable(p, "Test Cmd Tower", -1, 2);
    EXPECT_EQ(city->getX(), 0);
    EXPECT_EQ(tower->getX(), 3);
    Server_Card *b1 = playToTable(p, "Test Bear", -1, 0);
    Server_Card *b2 = playToTable(p, "Test Bear", -1, 0);
    EXPECT_EQ(b1->getX(), 0);
    EXPECT_EQ(b2->getX(), 1);

    // Tear down and test explicit drag, undo, and eval-cache parity with automation on.
    delete game;
    game = nullptr;
    startGame(true, "Test UG Cmdr", true);
    p = players[0];

    // Manual explicit drop places at requested column.
    Server_Card *dropped = playToTable(p, "Test Forest", 6, 2);
    EXPECT_EQ(dropped->getX(), 6);

    // Undo restores prior state cleanly.
    Server_Card *soldierSpell = castAndResolve(p, "Test Soldier Spell");
    ASSERT_NE(soldierSpell, nullptr);
    ASSERT_EQ(tableCardsNamed(p, "Soldier Token").size(), 4);
    undoResolve(p);
    EXPECT_EQ(tableCardsNamed(p, "Soldier Token").size(), 0);

    // Eval cache enabled vs disabled parity with Blood Moon, Swamp, Urborg, City of Brass, and Command Tower.
    auto runParity = [&](bool cacheEnabled) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        delete game;
        game = nullptr;
        startGame(true, "Test UG Cmdr", true);
        Server_Player *pl = players[0];
        playToTable(pl, "Test Blood Moon", -1, 1);
        Server_Card *m = playToTable(pl, "Test Mountain", -1, 2);
        Server_Card *s = playToTable(pl, "Test Swamp", -1, 2);
        Server_Card *u = playToTable(pl, "Test Urborg", -1, 2);
        Server_Card *c = playToTable(pl, "Test Any Pain", -1, 2);
        Server_Card *t = playToTable(pl, "Test Cmd Tower", -1, 2);
        EXPECT_EQ(u->getX(), s->getX() + 1); // Urborg groups with Swamp even under Blood Moon
        EXPECT_NE(u->getX() / 3, m->getX() / 3);
        EXPECT_EQ(t->getX(), c->getX() + 1);
        return QList<int>{m->getX(), s->getX(), u->getX(), c->getX(), t->getX()};
    };
    EXPECT_EQ(runParity(true), runParity(false));
}

} // namespace
