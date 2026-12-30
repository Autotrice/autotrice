/** @file statics_set_pt_color_test.cpp
 *  @brief W21-3: Set P/T and color statics with timestamp ordering.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"set_black", "Name:Test Set Black\nManaCost:1 B\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature | SetColor$ Black\n"},
    {"set_blue", "Name:Test Set Blue\nManaCost:1 U\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature | SetColor$ Blue\n"},
    {"set_blue_b", "Name:Test Set Blue B\nManaCost:2 U\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature | SetColor$ Blue\n"},
    {"set_pair_ur", "Name:Test Set UR\nManaCost:2\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature | SetColor$ Blue & Red\n"},
    {"set_pair_ru", "Name:Test Set RU\nManaCost:2\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature | SetColor$ Red & Blue\n"},
    {"add_red", "Name:Test Add Red\nManaCost:1 R\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature | AddColor$ Red\n"},
    {"add_white", "Name:Test Add White\nManaCost:1 W\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature | AddColor$ White\n"},
    {"add_blue", "Name:Test Add Blue\nManaCost:1 U\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature | AddColor$ Blue\n"},
    {"color_cda", "Name:Test Color CDA\nManaCost:3\nTypes:Artifact Creature\nPT:2/2\n"
                  "S:Mode$ Continuous | CharacteristicDefining$ True | SetColor$ All\n"},
    {"anim_red", "Name:Test Color Anim\nManaCost:1 R\nTypes:Instant\n"
                 "A:SP$ Animate | ValidTgts$ Creature | Colors$ Red | OverwriteColors$ True\n"},
    {"anim_add_red", "Name:Test Add Color Anim\nManaCost:1 R\nTypes:Instant\n"
                     "A:SP$ Animate | ValidTgts$ Creature | Colors$ Red | OverwriteColors$ False\n"},
    {"shatter", "Name:Test Shatter\nManaCost:1 R\nTypes:Instant\n"
                "A:SP$ Destroy | ValidTgts$ Permanent\n"},
    {"dfc_color", "Name:Test DFC Color\nManaCost:2 U\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature | SetColor$ Blue\n"
                  "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
                  "Name:Test DFC Color Back\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature | SetColor$ White\n"},
    {"effect_color_src", "Name:Test Effect Color Source\nManaCost:1 W\nTypes:Instant\n"
                         "SVar:EffColorST:Mode$ Continuous | Affected$ Creature | SetColor$ White\n"},
    {"blue_buff", "Name:Test Blue Buff\nManaCost:1 U\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature.Blue | SetPower$ 5 | SetToughness$ 5\n"},
    {"cda_counter", "Name:Test Counter CDA\nManaCost:2 G\nTypes:Creature\nPT:*/*\n"
                    "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
                    "SVar:X:Count$CardCounters.P1P1\n"},
    {"set_power_only", "Name:Test Set Power Only\nManaCost:2 R\nTypes:Enchantment\n"
                       "S:Mode$ Continuous | Affected$ Creature | SetPower$ 6\n"},
    {"dark_mantle", "Name:Test Dark Mantle\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:2\n"
                    "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 2 | "
                    "AddToughness$ 2 | AddKeyword$ Intimidate | AddType$ Zombie | RemoveCreatureTypes$ True | "
                    "SetColor$ Black\n"},
    // Fallaji Wayfarer's shape: its own colour, on the battlefield and (since #3484) in every other zone.
    {"every_color", "Name:Test Every Color\nManaCost:G\nTypes:Creature Scout\nPT:1/1\n"
                    "S:Mode$ Continuous | EffectZone$ All | Affected$ Card.Self | CharacteristicDefining$ False | "
                    "SetColor$ All\n"},
    {"command_color", "Name:Test Command Color\nManaCost:2\nTypes:Enchantment\n"
                      "S:Mode$ Continuous | EffectZone$ Command | Affected$ Creature | SetColor$ Black\n"},
    {"plain_land", "Name:Test Plain Land\nTypes:Land\n"},
    {"toxic_lands", "Name:Test Toxic Lands\nManaCost:2 G\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Land | AddAbility$ Mana | RemoveAllAbilities$ True\n"
                    "SVar:Mana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1 | SpellDescription$ Add one mana.\n"},
    {"strip_lands", "Name:Test Strip Lands\nManaCost:2 U\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Land | RemoveAllAbilities$ True\n"},
    {"manual_spell", "Name:Test Manual Spell\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBBogus\n"
                     "SVar:DBBogus:DB$ GenericChoice | Bogus$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear",           "Test Set Black",    "Test Set Blue",       "Test Set Blue B",
          "Test Set UR",         "Test Set RU",       "Test Add Red",        "Test Add White",
          "Test Add Blue",       "Test Color CDA",    "Test Color Anim",     "Test Color Anim",
          "Test Add Color Anim", "Test Shatter",      "Test DFC Color",      "Test Effect Color Source",
          "Test Blue Buff",      "Test Counter CDA",  "Test Set Power Only", "Test Manual Spell",
          "Test Dark Mantle",    "Test Plain Land",   "Test Toxic Lands",    "Test Strip Lands",
          "Test Every Color",    "Test Command Color"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StaticsSetPtColorTest : public ::testing::Test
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

    static void attach(Server_Player *owner, Server_Card *aura, Server_Card *target)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    static Server_Card *findCard(Server_Player *player, const QString &name, const char *from = ZoneNames::DECK)
    {
        for (Server_Card *card : zone(player, from)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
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

    static void moveCard(Server_Player *fromPlayer,
                         Server_Card *card,
                         const char *fromZone,
                         Server_Player *toPlayer,
                         const char *toZone)
    {
        Server_CardZone *src = zone(fromPlayer, fromZone);
        Server_CardZone *dst = zone(toPlayer, toZone);
        CardToMove move;
        move.set_card_id(qstrcmp(fromZone, ZoneNames::DECK) == 0 ? src->getCards().indexOf(card) : card->getId());
        GameEventStorage ges;
        ASSERT_EQ(fromPlayer->moveCard(ges, src, {&move}, dst, 0, 0), Response::RespOk);
    }

    static void
    drawTargetArrow(Server_Player *caster, Server_Card *source, Server_Player *targetOwner, Server_Card *tgt)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(source->getId());
        cmd.set_target_player_id(targetOwner->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(tgt->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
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

    rules::CardFacts facts(const Server_Card *card, bool youControl = true) const
    {
        return serverrules::factsOf(server.library, card, youControl);
    }

    QSet<const Server_Card *> recompute()
    {
        GameEventStorage ges;
        QSet<const Server_Card *> unsure;
        recomputePtStatics(game, server.library, ges, &unsure);
        return unsure;
    }
};

TEST_F(StaticsSetPtColorTest, CompetingSetColorStaticsOrderByTimestampAndUndoRestores)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    // Player 1 plays Set Blue first (older), then Player 0 plays Set Black later (newer).
    // Seat order would have put Player 1 after Player 0; timestamp order must make Set Black win.
    Server_Card *setBlue = put(players[1], "Test Set Blue");
    Server_Card *setBlack = put(players[0], "Test Set Black");
    ASSERT_TRUE(bear && setBlue && setBlack);

    const rules::CardFacts f1 = facts(bear);
    EXPECT_TRUE(f1.colorsKnown);
    EXPECT_EQ(f1.colors, QStringList{"Black"});

    // Flipping setBlue face down then face up gives setBlue a newer timestamp than setBlack.
    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_FlipCard flipDown;
    flipDown.set_zone(ZoneNames::TABLE);
    flipDown.set_card_id(setBlue->getId());
    flipDown.set_face_down(true);
    ASSERT_EQ(players[1]->cmdFlipCard(flipDown, rc, ges), Response::RespOk);
    EXPECT_EQ(facts(bear).colors, QStringList{"Black"});

    Command_FlipCard flipUp;
    flipUp.set_zone(ZoneNames::TABLE);
    flipUp.set_card_id(setBlue->getId());
    flipUp.set_face_down(false);
    ASSERT_EQ(players[1]->cmdFlipCard(flipUp, rc, ges), Response::RespOk);
    const rules::CardFacts f2 = facts(bear);
    EXPECT_TRUE(f2.colorsKnown);
    EXPECT_EQ(f2.colors, QStringList{"Blue"});

    // Destroying setBlue falls back to setBlack; undoing destruction restores setBlue's winning timestamp.
    Server_Card *shatter = put(players[0], "Test Shatter", ZoneNames::STACK);
    ASSERT_NE(shatter, nullptr);
    drawTargetArrow(players[0], shatter, players[1], setBlue);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(players[0], shatter, resGes), Response::RespOk);
    EXPECT_EQ(facts(bear).colors, QStringList{"Black"});

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    const rules::CardFacts f3 = facts(bear);
    EXPECT_TRUE(f3.colorsKnown);
    EXPECT_EQ(f3.colors, QStringList{"Blue"});
}

TEST_F(StaticsSetPtColorTest, EffectZoneAllAppliesFromTheBattlefieldAndCommandDoesNot)
{
    startGame();
    Server_Card *every = put(players[0], "Test Every Color");
    ASSERT_NE(every, nullptr);
    QStringList colors = facts(every).colors;
    colors.sort();
    EXPECT_EQ(colors, (QStringList{"Black", "Blue", "Green", "Red", "White"}));

    Server_Card *bear = put(players[0], "Test Bear");
    const QStringList printed = facts(bear).colors;
    ASSERT_NE(put(players[0], "Test Command Color"), nullptr);
    EXPECT_EQ(facts(bear).colors, printed) << "a command-zone static does nothing from the battlefield";
}

TEST_F(StaticsSetPtColorTest, TiedSetColorStaticsStayManualOnlyWhenResultsDiffer)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *sBlack = findCard(players[0], "Test Set Black");
    Server_Card *sBlue = findCard(players[0], "Test Set Blue");
    Server_Card *blueBuff = put(players[0], "Test Blue Buff");
    ASSERT_TRUE(bear && sBlack && sBlue && blueBuff);

    // Move two differing SetColor statics in one batch: shared timestamp -> colorsKnown false (manual).
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    CardToMove m1;
    m1.set_card_id(deck->getCards().indexOf(sBlack));
    CardToMove m2;
    m2.set_card_id(deck->getCards().indexOf(sBlue));
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, deck, {&m1, &m2}, table, 0, 0), Response::RespOk);

    EXPECT_FALSE(facts(bear).colorsKnown);
    EXPECT_TRUE(recompute().contains(bear)) << "color-gated P/T static must stay manual when color is tied";

    // A later Animate that overwrites color resolves the tie; undoing Animate restores the tie.
    Server_Card *anim = put(players[0], "Test Color Anim", ZoneNames::STACK);
    ASSERT_NE(anim, nullptr);
    drawTargetArrow(players[0], anim, players[0], bear);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(players[0], anim, resGes), Response::RespOk);
    const rules::CardFacts resolved = facts(bear);
    EXPECT_TRUE(resolved.colorsKnown);
    EXPECT_EQ(resolved.colors, QStringList{"Red"});
    EXPECT_FALSE(recompute().contains(bear));

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(facts(bear).colorsKnown);

    // Remove differing setters, then test two tied setters with the same color set (Blue & Red vs Red & Blue).
    moveCard(players[0], sBlack, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    moveCard(players[0], sBlue, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);

    Server_Card *ur = findCard(players[0], "Test Set UR");
    Server_Card *ru = findCard(players[0], "Test Set RU");
    ASSERT_TRUE(ur && ru);
    CardToMove m3;
    m3.set_card_id(deck->getCards().indexOf(ur));
    CardToMove m4;
    m4.set_card_id(deck->getCards().indexOf(ru));
    ASSERT_EQ(players[0]->moveCard(ges, deck, {&m3, &m4}, table, 0, 0), Response::RespOk);
    const rules::CardFacts samePair = facts(bear);
    EXPECT_TRUE(samePair.colorsKnown);
    EXPECT_TRUE(samePair.colors.contains("Blue"));
    EXPECT_TRUE(samePair.colors.contains("Red"));
    EXPECT_EQ(samePair.colors.size(), 2);
}

TEST_F(StaticsSetPtColorTest, SetColorAfterAnimateWinsAndCdaAppliesBeforeNonCda)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *anim = put(players[0], "Test Color Anim", ZoneNames::STACK);
    ASSERT_TRUE(bear && anim);
    drawTargetArrow(players[0], anim, players[0], bear);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], anim, ges), Response::RespOk);
    EXPECT_EQ(facts(bear).colors, QStringList{"Red"});

    // SetColor static entering AFTER Animate has a later timestamp and wins over Animate.
    Server_Card *setBlue = put(players[0], "Test Set Blue");
    ASSERT_NE(setBlue, nullptr);
    const rules::CardFacts afterStatic = facts(bear);
    EXPECT_TRUE(afterStatic.colorsKnown);
    EXPECT_EQ(afterStatic.colors, QStringList{"Blue"});

    // A second Animate resolving AFTER Set Blue beats Set Blue.
    Server_Card *anim2 = put(players[0], "Test Color Anim", ZoneNames::STACK);
    ASSERT_NE(anim2, nullptr);
    drawTargetArrow(players[0], anim2, players[0], bear);
    ASSERT_EQ(resolve(players[0], anim2, ges), Response::RespOk);
    EXPECT_EQ(facts(bear).colors, QStringList{"Red"});

    // CR 613.3a: Characteristic-defining SetColor$ applies before non-CDA SetColor$ regardless of timestamp.
    Server_Card *setBlack = put(players[0], "Test Set Black");
    Server_Card *cda = put(players[0], "Test Color CDA");
    ASSERT_TRUE(setBlack && cda);
    EXPECT_GT(cda->getTimestamp(), setBlack->getTimestamp());
    const rules::CardFacts cdaFacts = facts(cda);
    EXPECT_TRUE(cdaFacts.colorsKnown);
    EXPECT_EQ(cdaFacts.colors, QStringList{"Black"});

    // Removing setBlack and setBlue reveals the CDA's five colors.
    moveCard(players[0], setBlack, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    moveCard(players[0], setBlue, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    EXPECT_EQ(facts(cda).colors, (QStringList{"White", "Blue", "Black", "Red", "Green"}));
}

TEST_F(StaticsSetPtColorTest, AddColorAndEffectStaticAndDfcTransformOrdering)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *addRed = put(players[0], "Test Add Red");
    ASSERT_TRUE(bear && addRed);
    EXPECT_TRUE(facts(bear).colorsKnown);
    EXPECT_EQ(facts(bear).colors, (QStringList{"Green", "Red"}));

    // SetColor entering after AddColor overwrites the added color.
    Server_Card *setBlue = put(players[0], "Test Set Blue");
    ASSERT_NE(setBlue, nullptr);
    EXPECT_EQ(facts(bear).colors, QStringList{"Blue"});

    // An additive Animate resolving after Set Blue adds Red on top of Blue.
    Server_Card *animAdd = put(players[0], "Test Add Color Anim", ZoneNames::STACK);
    ASSERT_NE(animAdd, nullptr);
    drawTargetArrow(players[0], animAdd, players[0], bear);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], animAdd, ges), Response::RespOk);
    EXPECT_EQ(facts(bear).colors, (QStringList{"Blue", "Red"}));

    // EffectStatic with SetColor$ White added later wins over both.
    Server_Card *effSrc = put(players[0], "Test Effect Color Source", ZoneNames::GRAVE);
    ASSERT_NE(effSrc, nullptr);
    EffectStatic entry;
    entry.controllerId = players[0]->getPlayerId();
    entry.sourcePlayerId = players[0]->getPlayerId();
    entry.sourceCardId = effSrc->getId();
    entry.sourceCard = effSrc;
    entry.statics = {QStringLiteral("EffColorST")};
    game->addEffectStatic(entry);
    EXPECT_EQ(facts(bear).colors, QStringList{"White"});
    game->removeEffectStatic(entry);

    // Transforming a DFC restamps it so its back face beats an older SetColor$ static.
    Server_Card *dfc = put(players[0], "Test DFC Color");
    Server_Card *addWhite = put(players[0], "Test Add White");
    ASSERT_TRUE(dfc && addWhite);
    EXPECT_EQ(facts(bear).colors, (QStringList{"Blue", "White"}));
    Command_SetCardAttr transformCmd;
    transformCmd.set_zone(ZoneNames::TABLE);
    transformCmd.set_card_id(dfc->getId());
    transformCmd.set_attribute(AttrActiveFace);
    transformCmd.set_attr_value("Test DFC Color Back");
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdSetCardAttr(transformCmd, rc, ges), Response::RespOk);
    EXPECT_EQ(facts(bear).colors, QStringList{"White"});

    // Tied Set + Add (with differing color) stays manual.
    moveCard(players[0], dfc, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    moveCard(players[0], addWhite, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    moveCard(players[0], addRed, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    moveCard(players[0], setBlue, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    Server_Card *sBlue = findCard(players[0], "Test Set Blue", ZoneNames::GRAVE);
    Server_Card *aRed = findCard(players[0], "Test Add Red", ZoneNames::GRAVE);
    ASSERT_TRUE(sBlue && aRed);
    CardToMove m1;
    m1.set_card_id(sBlue->getId());
    CardToMove m2;
    m2.set_card_id(aRed->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&m1, &m2},
                                   zone(players[0], ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    EXPECT_FALSE(facts(bear).colorsKnown) << "tied SetColor and AddColor with new color must stay manual";
}

TEST_F(StaticsSetPtColorTest, CdaCounterAndPartialSetPtAndAutomationOff)
{
    startGame();
    Server_Card *cdaCounter = put(players[0], "Test Counter CDA");
    ASSERT_NE(cdaCounter, nullptr);
    recompute();
    EXPECT_EQ(cdaCounter->getPT(), "0/0");
    ASSERT_TRUE(cdaCounter->setCounterByType(QStringLiteral("+1/+1"), 2));
    recompute();
    // 2 from CDA (Count$CardCounters.P1P1) + 2 from +1/+1 counters in Layer 7c = 4/4.
    EXPECT_EQ(cdaCounter->getPT(), "4/4");

    // Partial SetPower$ only updates power and preserves toughness (2 from CDA + 2 from counters = 4).
    Server_Card *setPow = put(players[0], "Test Set Power Only");
    ASSERT_NE(setPow, nullptr);
    recompute();
    EXPECT_EQ(cdaCounter->getPT(), "8/4") << "base 6/2 + two +1/+1 counters = 8/4";

    // Automation off: statics don't compute P/T and unsupported spells stay manual.
    delete game;
    game = nullptr;
    startGame(false, false);
    Server_Card *bearOff = put(players[0], "Test Bear");
    Server_Card *setPowOff = put(players[0], "Test Set Power Only");
    ASSERT_TRUE(bearOff && setPowOff);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    EXPECT_NE(bearOff->getPT(), "6/2");

    Server_Card *manualSpell = put(players[0], "Test Manual Spell", ZoneNames::STACK);
    ASSERT_NE(manualSpell, nullptr);
    EXPECT_NE(resolve(players[0], manualSpell, ges), Response::RespOk);
}

} // namespace

// J2d: one line removes creature types, sets a color, adds a type and grants a keyword and P/T.
TEST_F(StaticsSetPtColorTest, TypeRemovingLineWithSetColorKeywordAndPtRunsAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *mantle = put(players[0], "Test Dark Mantle");
    ASSERT_TRUE(bear && mantle);
    attach(players[0], mantle, bear);
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), QString("4/4"));
    const rules::CardFacts on = facts(bear);
    EXPECT_EQ(on.types, (QStringList{"Creature", "Zombie"}));
    EXPECT_TRUE(on.colorsKnown);
    EXPECT_EQ(on.colors, QStringList{"Black"});
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, bear).keywords.contains("Intimidate"));
    moveCard(players[0], mantle, ZoneNames::TABLE, players[0], ZoneNames::GRAVE);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("2/2"));
    EXPECT_EQ(facts(bear).types, (QStringList{"Creature", "Bear"}));
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, bear).keywords.isEmpty());
}

// J2d: a grant on a `RemoveAllAbilities$` line survives its own line's removal (Toxicrene), but not a later removal.
TEST_F(StaticsSetPtColorTest, SameLineAddAbilitySurvivesOwnRemovalAndNotALaterOne)
{
    startGame();
    Server_Card *land = put(players[0], "Test Plain Land");
    ASSERT_NE(land, nullptr);
    EXPECT_TRUE(grantedManaOf(game, server.library, land).lines.isEmpty());
    Server_Card *toxic = put(players[1], "Test Toxic Lands");
    ASSERT_NE(toxic, nullptr);
    GrantedManaSet granted = grantedManaOf(game, server.library, land);
    EXPECT_EQ(granted.lines.size(), 1);
    EXPECT_FALSE(granted.unknown);
    // A removal from a card that entered later wins over the grant (CR 613.7).
    Server_Card *strip = put(players[2], "Test Strip Lands");
    ASSERT_NE(strip, nullptr);
    granted = grantedManaOf(game, server.library, land);
    EXPECT_TRUE(granted.lines.isEmpty());
    EXPECT_FALSE(granted.unknown);
    moveCard(players[2], strip, ZoneNames::TABLE, players[2], ZoneNames::GRAVE);
    EXPECT_EQ(grantedManaOf(game, server.library, land).lines.size(), 1);
    moveCard(players[1], toxic, ZoneNames::TABLE, players[1], ZoneNames::GRAVE);
    EXPECT_TRUE(grantedManaOf(game, server.library, land).lines.isEmpty());
}
