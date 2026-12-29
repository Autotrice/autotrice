/** @file remove_types_static_server_test.cpp
 *  @brief Layer 4 type changes from Continuous statics (RemoveType$, RemoveCardTypes$, RemoveCreatureTypes$,
 *         AddAllCreatureTypes$) as factsOf, boards, selectors and the P/T recompute see them. Made-up cards in the
 *         shape of real ones.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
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
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"god", "Name:Test God\nManaCost:3 B\nTypes:Legendary Enchantment Creature God\nPT:5/7\nK:Indestructible\n"
            "S:Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | CheckSVar$ X | SVarCompare$ LT5\n"
            "SVar:X:Count$Devotion.Black\n"},
    {"shrine", "Name:Test Shrine\nManaCost:B B B B\nTypes:Enchantment\n"},
    {"anthem", "Name:Test Anthem\nManaCost:1 W W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"humble", "Name:Test Humble\nManaCost:2 W W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True | SetPower$ 1 | SetToughness$ 1\n"},
    {"starfield", "Name:Test Starfield\nManaCost:4 W\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Enchantment.YouCtrl+nonAura+Other | AddType$ Creature\n"},
    {"altar", "Name:Test Altar\nManaCost:3\nTypes:Artifact\nS:Mode$ Devotion | ValidPlayer$ You\n"},
    {"larder", "Name:Test Larder\nManaCost:3 G\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.Other | AddType$ Artifact & Food\n"},
    {"mutation", "Name:Test Mutation\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Artifact & Creature & Insect | "
                 "RemoveCardTypes$ True | RemoveCreatureTypes$ True\n"},
    {"elkhood", "Name:Test Elkhood\nManaCost:1 G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddType$ Creature & Elk | "
                "RemoveCardTypes$ True | RemoveCreatureTypes$ True\n"},
    {"luxury", "Name:Test Luxury\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:3\n"
               "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Permanent | AddType$ Creature | "
               "RemoveType$ Planeswalker\n"},
    {"bog", "Name:Test Bog\nManaCost:no cost\nTypes:Legendary Land\n"
            "S:Mode$ Continuous | Affected$ Land | AddType$ Swamp\n"},
    {"sweep",
     "Name:Test Sweep\nManaCost:2 B\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Permanent.tapped+YouCtrl\n"},
    {"construct", "Name:Test Construct\nManaCost:3\nTypes:Legendary Artifact Creature Construct Equipment\nPT:3/3\n"},
    {"stars", "Name:Test Stars\nManaCost:3 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
              "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Enchantment | RemoveCardTypes$ True\n"},
    {"mantle", "Name:Test Mantle\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:4\n"
               "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddType$ Zombie | "
               "RemoveCreatureTypes$ True\n"},
    {"shroud", "Name:Test Shroud\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:4\n"
               "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddType$ Spirit | "
               "RemoveCreatureTypes$ True\n"},
    {"wings", "Name:Test Wings\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:4\n"
              "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddType$ Angel\n"},
    {"shifter", "Name:Test Shifter\nManaCost:2\nTypes:Creature Shapeshifter\nPT:1/1\nK:Changeling\n"},
    {"typeshifter", "Name:Test Typeshifter\nManaCost:2\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAllCreatureTypes$ True\n"},
    {"typebond", "Name:Test Typebond\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddAllCreatureTypes$ True\n"},
    {"typepurge", "Name:Test Typepurge\nManaCost:2\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature.YouCtrl | RemoveCreatureTypes$ True\n"},
    {"typeall", "Name:Test Typeall\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Permanent.YouCtrl | AddAllCreatureTypes$ True\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"thaw",
     "Name:Test Thaw\nManaCost:3 R\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land | RemoveType$ Snow\n"},
    {"tundra", "Name:Test Glacier\nManaCost:no cost\nTypes:Snow Land Desert\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U B\nTypes:Legendary Planeswalker Kaito\nLoyalty:4\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | Condition$ PlayerTurn | AddType$ Creature & Ninja | "
               "RemoveCardTypes$ True | SetPower$ 3 | SetToughness$ 4 | AddKeyword$ Hexproof\n"},
    // A SetName$ read from a choice other than ChosenName is not read by any layer (a written one is since #3766), so
    // the line stays manual and the refusal test below sees no type change. (Without it the line is automated now that
    // RemoveAllAbilities$ shares a line with a type removal.)
    {"merchant", "Name:Test Merchant\nManaCost:U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | RemoveAllAbilities$ True | "
                 "AddType$ Citizen | RemoveCreatureTypes$ True | SetName$ ChosenCard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString(script[1]).section('\n', 0, 0).mid(5);
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RemoveTypesStaticTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    void attach(Server_Player *owner, Server_Card *aura, Server_Card *target)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(aura->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    GrantedKeywords kw(const Server_Card *card)
    {
        return grantedKeywordsOf(game, server.library, card);
    }

    QStringList typesOf(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true).types;
    }

    bool changelingOf(const Server_Card *card, bool youControl = true)
    {
        return serverrules::factsOf(server.library, card, youControl).changeling;
    }

    /// How many permanents on @p controller's board match @p selector; -1 when one can't be decided.
    int count(const char *selector, bool typesMutable = false)
    {
        const QList<Server_Player *> all = {players[0], players[1]};
        const rules::BoardView board = serverrules::buildBoard(all, server.library, players[0], nullptr, typesMutable);
        const rules::ValidSelector valid = rules::ValidSelector::parse(selector);
        int n = 0;
        for (const rules::CardFacts &facts : board.battlefield) {
            const rules::Match m = valid.matches(facts);
            if (m == rules::Match::Unknown) {
                return -1;
            }
            n += m == rules::Match::Yes ? 1 : 0;
        }
        return n;
    }

    bool anyTypeChange()
    {
        return serverrules::anyTypeChangingStatic({players[0], players[1]}, server.library);
    }

    QSet<const Server_Card *> recompute()
    {
        GameEventStorage ges;
        QSet<const Server_Card *> uncertain;
        recomputePtStatics(game, server.library, ges, &uncertain);
        return uncertain;
    }
};

TEST_F(RemoveTypesStaticTest, GodIsACreatureOnlyWithEnoughDevotion)
{
    startGame();
    Server_Card *god = put(players[0], "Test God", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    // Devotion 1: not a creature, and the God subtype goes with the card type (CR 205.1a).
    EXPECT_EQ(typesOf(god), (QStringList{"Legendary", "Enchantment"}));
    EXPECT_EQ(count("Creature.YouCtrl"), 1);
    EXPECT_EQ(count("Enchantment.YouCtrl"), 1);
    EXPECT_EQ(count("God"), 0);
    Server_Card *shrine = put(players[0], "Test Shrine", ZoneNames::TABLE);
    EXPECT_EQ(typesOf(god), (QStringList{"Legendary", "Enchantment", "Creature", "God"}));
    EXPECT_EQ(count("Creature.YouCtrl"), 2);
    EXPECT_EQ(count("God"), 1);
    move(players[0], shrine, ZoneNames::GRAVE);
    EXPECT_EQ(count("Creature.YouCtrl"), 1);
    // An opponent's black permanents are not your devotion.
    put(players[1], "Test Shrine", ZoneNames::TABLE);
    EXPECT_FALSE(typesOf(god).contains("Creature"));
}

// #3955: the server counts the devotion itself, so a God leaves no type in doubt, neither its own nor another card's.
TEST_F(RemoveTypesStaticTest, AGodLeavesTheOtherCreaturesTheirAnthem)
{
    startGame();
    Server_Card *god = put(players[0], "Test God", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Anthem", ZoneNames::TABLE);
    EXPECT_FALSE(anyTypeChange());
    EXPECT_FALSE(recompute().contains(bear));
    EXPECT_EQ(bear->getPT(), QString("3/3"));
    EXPECT_NE(god->getPT(), QString("6/8")); // no creature at devotion 1, so no anthem
    put(players[0], "Test Shrine", ZoneNames::TABLE);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("3/3"));
    EXPECT_EQ(god->getPT(), QString("6/8"));
}

TEST_F(RemoveTypesStaticTest, AGodLosesItsAbilitiesOnlyWhileItIsACreature)
{
    startGame();
    Server_Card *god = put(players[0], "Test God", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Anthem", ZoneNames::TABLE);
    put(players[0], "Test Humble", ZoneNames::TABLE);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("2/2")); // 1/1 (layer 7b), then the anthem (7c)
    {
        // The type is read first here: what it looks at on the way must not decide the loss.
        serverrules::BoardEvalScope scope(game, server.library);
        EXPECT_FALSE(typesOf(god).contains("Creature"));
        EXPECT_EQ(abilityLossOf(game, server.library, god).kind, AbilityLossKind::None);
        EXPECT_EQ(abilityLossOf(game, server.library, bear).kind, AbilityLossKind::Lost);
    }
    put(players[0], "Test Shrine", ZoneNames::TABLE);
    recompute();
    EXPECT_EQ(abilityLossOf(game, server.library, god).kind, AbilityLossKind::Lost);
    EXPECT_TRUE(typesOf(god).contains("Creature")); // the removal is a layer 4 effect, judged before the loss
    EXPECT_EQ(god->getPT(), QString("2/2"));
}

TEST_F(RemoveTypesStaticTest, ADevotionBonusCountsForTheGod)
{
    startGame();
    Server_Card *god = put(players[0], "Test God", ZoneNames::TABLE);
    put(players[0], "Test Shrine", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Test God", ZoneNames::TABLE);
    for (int i = 0; i < 2; ++i) {
        put(players[1], "Test Altar", ZoneNames::TABLE);
    }
    EXPECT_FALSE(anyTypeChange()); // two Gods, each settled by its own controller's devotion
    EXPECT_TRUE(typesOf(god).contains("Creature"));
    EXPECT_FALSE(typesOf(second).contains("Creature")); // 1 + 2
    put(players[1], "Test Shrine", ZoneNames::TABLE);
    EXPECT_TRUE(typesOf(second).contains("Creature"));
    // Something takes abilities away: whether an Altar keeps its bonus isn't settled here, so nor is the God.
    put(players[0], "Test Humble", ZoneNames::TABLE);
    EXPECT_TRUE(anyTypeChange());
}

// With another effect that could change the God's types, the order they apply in matters (CR 613.8): left in doubt.
TEST_F(RemoveTypesStaticTest, AGodStaysInDoubtWhileALineAffectsCreatures)
{
    startGame();
    put(players[0], "Test God", ZoneNames::TABLE);
    EXPECT_FALSE(anyTypeChange());
    Server_Card *larder = put(players[1], "Test Larder", ZoneNames::TABLE); // Ygra
    EXPECT_TRUE(anyTypeChange());
    EXPECT_EQ(count("Artifact", anyTypeChange()), -1);
    move(players[1], larder, ZoneNames::GRAVE);
    EXPECT_FALSE(anyTypeChange());
}

TEST_F(RemoveTypesStaticTest, AGodStaysInDoubtWhileAnAttachmentChangesItsTypes)
{
    // Darksteel Mutation, Kenrith's Transformation, Luxior
    for (const char *name : {"Test Mutation", "Test Elkhood", "Test Luxury"}) {
        SCOPED_TRACE(name);
        delete game;
        game = nullptr;
        for (auto *&ui : uis) {
            delete ui;
            ui = nullptr;
        }
        for (int i = 0; i < 2; ++i) {
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
        Server_Card *god = put(players[0], "Test God", ZoneNames::TABLE);
        Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *attachment = put(players[1], name, ZoneNames::TABLE);
        attach(players[1], attachment, bear);
        EXPECT_FALSE(anyTypeChange()); // on another permanent it doesn't concern the God
        attach(players[1], attachment, god);
        EXPECT_TRUE(anyTypeChange());
        EXPECT_EQ(count("Creature", anyTypeChange()), -1);
        move(players[1], attachment, ZoneNames::GRAVE);
        EXPECT_FALSE(anyTypeChange());
    }
}

TEST_F(RemoveTypesStaticTest, AGodStaysInDoubtWithBothALineForCreaturesAndAnAttachment)
{
    startGame();
    put(players[0], "Test Larder", ZoneNames::TABLE);
    Server_Card *god = put(players[0], "Test God", ZoneNames::TABLE);
    attach(players[0], put(players[0], "Test Luxury", ZoneNames::TABLE), god);
    EXPECT_TRUE(anyTypeChange());
}

TEST_F(RemoveTypesStaticTest, ALineForLandsLeavesAGodSettled)
{
    startGame();
    put(players[0], "Test God", ZoneNames::TABLE);
    put(players[0], "Test Bog", ZoneNames::TABLE); // Urborg
    EXPECT_FALSE(anyTypeChange());
}

TEST_F(RemoveTypesStaticTest, TypeTestsStayGuardedWhileATypeIsInDoubt)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test God", ZoneNames::TABLE);
    EXPECT_FALSE(anyTypeChange());
    EXPECT_EQ(count("Creature.YouCtrl", anyTypeChange()), 1);
    // A line that turns other permanents into creatures can depend on another type change (CR 613.8).
    Server_Card *starfield = put(players[0], "Test Starfield", ZoneNames::TABLE);
    EXPECT_TRUE(anyTypeChange());
    EXPECT_EQ(count("Creature.YouCtrl", anyTypeChange()), -1); // left to the players, never miscounted
    move(players[0], starfield, ZoneNames::GRAVE);
    EXPECT_FALSE(anyTypeChange());
    // A permanent with no script: its mana cost, and so the devotion, isn't known. An opponent's doesn't matter.
    put(players[1], "Forest", ZoneNames::TABLE);
    EXPECT_FALSE(anyTypeChange());
    Server_Card *unread = put(players[0], "Forest", ZoneNames::TABLE);
    EXPECT_TRUE(anyTypeChange());
    move(players[0], unread, ZoneNames::GRAVE);
    EXPECT_FALSE(anyTypeChange());
    // J2d: an ungated creature-type removal whose selector reads no type is applied in layer order by factsOf, so it
    // no longer blocks type tests (it did before: a Zombie-making equipment left every creature count unknown).
    put(players[0], "Test Mantle", ZoneNames::TABLE);
    EXPECT_FALSE(anyTypeChange());
    EXPECT_EQ(count("Creature.YouCtrl", anyTypeChange()), 1);
}

TEST_F(RemoveTypesStaticTest, UndoingASweepGivesTheGodItsTypeBack)
{
    startGame();
    Server_Card *god = put(players[0], "Test God", ZoneNames::TABLE);
    Server_Card *shrine = put(players[0], "Test Shrine", ZoneNames::TABLE);
    shrine->setTapped(true);
    ASSERT_TRUE(typesOf(god).contains("Creature"));
    Server_Card *sweep = put(players[0], "Test Sweep", ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(sweep->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(count("Enchantment.YouCtrl"), 1);
    EXPECT_FALSE(typesOf(god).contains("Creature"));
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(count("Enchantment.YouCtrl"), 2);
    EXPECT_TRUE(typesOf(god).contains("Creature"));
}

TEST_F(RemoveTypesStaticTest, AuraMakesTheCreatureOnlyAnEnchantment)
{
    startGame();
    Server_Card *construct = put(players[0], "Test Construct", ZoneNames::TABLE);
    Server_Card *stars = put(players[0], "Test Stars", ZoneNames::TABLE);
    EXPECT_TRUE(typesOf(construct).contains("Creature"));
    attach(players[0], stars, construct);
    // The supertype stays; artifact and creature subtypes go with their card types.
    EXPECT_EQ(typesOf(construct), (QStringList{"Legendary", "Enchantment"}));
    EXPECT_EQ(count("Creature"), 0);
    EXPECT_EQ(count("Artifact"), 0);
    move(players[0], stars, ZoneNames::GRAVE);
    EXPECT_EQ(typesOf(construct), (QStringList{"Legendary", "Artifact", "Creature", "Construct", "Equipment"}));
}

TEST_F(RemoveTypesStaticTest, CreatureTypeRemovalsApplyInTimestampOrder)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *wings = put(players[0], "Test Wings", ZoneNames::TABLE);
    attach(players[0], wings, bear);
    EXPECT_EQ(typesOf(bear), (QStringList{"Creature", "Bear", "Angel"}));
    Server_Card *mantle = put(players[0], "Test Mantle", ZoneNames::TABLE);
    attach(players[0], mantle, bear);
    EXPECT_EQ(typesOf(bear), (QStringList{"Creature", "Zombie"})); // the earlier Angel goes too
    Server_Card *shroud = put(players[0], "Test Shroud", ZoneNames::TABLE);
    attach(players[0], shroud, bear);
    EXPECT_EQ(typesOf(bear), (QStringList{"Creature", "Spirit"})); // the later one wins
    EXPECT_EQ(count("Creature.Zombie"), 0);
    EXPECT_EQ(count("Creature.Spirit"), 1);
    Server_Card *lateWings = put(players[0], "Test Wings", ZoneNames::TABLE);
    attach(players[0], lateWings, bear);
    EXPECT_EQ(typesOf(bear), (QStringList{"Creature", "Spirit", "Angel"})); // added after the removals
}

TEST_F(RemoveTypesStaticTest, AChangelingLosesEveryCreatureType)
{
    startGame();
    Server_Card *shifter = put(players[0], "Test Shifter", ZoneNames::TABLE);
    EXPECT_EQ(count("Elf"), 1);
    Server_Card *mantle = put(players[0], "Test Mantle", ZoneNames::TABLE);
    attach(players[0], mantle, shifter);
    EXPECT_EQ(count("Elf"), 0);
    EXPECT_EQ(count("Zombie"), 1);
}

TEST_F(RemoveTypesStaticTest, ASupertypeGoesAloneAndComesBack)
{
    startGame();
    Server_Card *land = put(players[0], "Test Glacier", ZoneNames::TABLE);
    EXPECT_EQ(typesOf(land), (QStringList{"Snow", "Land", "Desert"}));
    Server_Card *thaw = put(players[1], "Test Thaw", ZoneNames::TABLE);
    EXPECT_EQ(typesOf(land), (QStringList{"Land", "Desert"}));
    move(players[1], thaw, ZoneNames::GRAVE);
    EXPECT_TRUE(typesOf(land).contains("Snow"));
}

TEST_F(RemoveTypesStaticTest, PlaneswalkerIsANinjaCreatureOnItsControllersTurn)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Walker", ZoneNames::TABLE);
    game->setActivePlayer(players[0]->getPlayerId());
    EXPECT_EQ(typesOf(walker), (QStringList{"Legendary", "Creature", "Ninja"})); // Kaito is no creature type
    EXPECT_FALSE(recompute().contains(walker));
    EXPECT_EQ(walker->getPT(), QString("3/4"));
    EXPECT_EQ(kw(walker).keywords, (QStringList{"Hexproof"}));
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_EQ(typesOf(walker), (QStringList{"Legendary", "Planeswalker", "Kaito"}));
    recompute();
    EXPECT_TRUE(walker->getPT().isEmpty());
    EXPECT_TRUE(kw(walker).keywords.isEmpty());
}

TEST_F(RemoveTypesStaticTest, ARefusedLineChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *merchant = put(players[0], "Test Merchant", ZoneNames::TABLE);
    attach(players[0], merchant, bear);
    EXPECT_EQ(typesOf(bear), (QStringList{"Creature", "Bear"}));
    EXPECT_TRUE(anyTypeChange());
}

// CONT-GRANTS-4: AddAllCreatureTypes$ is the changeling grant, for the creatures the static affects.
TEST_F(RemoveTypesStaticTest, AddAllCreatureTypesGivesYourCreaturesEveryCreatureType)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(mine && theirs);
    EXPECT_FALSE(changelingOf(mine));
    EXPECT_EQ(count("Elf.YouCtrl"), 0);
    Server_Card *shifter = put(players[0], "Test Typeshifter", ZoneNames::TABLE);
    EXPECT_TRUE(changelingOf(mine));
    EXPECT_FALSE(changelingOf(theirs, false)); // Creature.YouCtrl only
    EXPECT_EQ(count("Elf.YouCtrl"), 1);
    move(players[0], shifter, ZoneNames::GRAVE);
    EXPECT_FALSE(changelingOf(mine));
    EXPECT_EQ(count("Elf.YouCtrl"), 0);
}

TEST_F(RemoveTypesStaticTest, AddAllCreatureTypesOnASingleAffectedCard)
{
    startGame();
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bond = put(players[0], "Test Typebond", ZoneNames::TABLE);
    ASSERT_TRUE(first && second && bond);
    attach(players[0], bond, first);
    EXPECT_TRUE(changelingOf(first));
    EXPECT_FALSE(changelingOf(second));
    EXPECT_EQ(count("Elf"), 1);
    move(players[0], bond, ZoneNames::GRAVE);
    EXPECT_FALSE(changelingOf(first));
}

TEST_F(RemoveTypesStaticTest, ALaterCreatureTypeRemovalWinsOverAddAllCreatureTypes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear);
    put(players[0], "Test Typeshifter", ZoneNames::TABLE);
    EXPECT_TRUE(changelingOf(bear));
    Server_Card *purge = put(players[0], "Test Typepurge", ZoneNames::TABLE);
    EXPECT_FALSE(changelingOf(bear));
    EXPECT_EQ(count("Elf"), 0);
    move(players[0], purge, ZoneNames::GRAVE);
    EXPECT_TRUE(changelingOf(bear));
    // The other way round too: a removal after a grant wins, a grant after the removal gives them back.
    put(players[0], "Test Typepurge", ZoneNames::TABLE);
    EXPECT_FALSE(changelingOf(bear));
    put(players[0], "Test Typeshifter", ZoneNames::TABLE);
    EXPECT_TRUE(changelingOf(bear));
}

TEST_F(RemoveTypesStaticTest, AddAllCreatureTypesReadsTheSameWithAndWithoutTheBoardCache)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear);
    put(players[0], "Test Typeshifter", ZoneNames::TABLE);
    Server_Card *purge = put(players[0], "Test Typepurge", ZoneNames::TABLE);
    ASSERT_TRUE(purge);
    // The cached board (typeGrantCards in ensureStaticIndex) answers like the uncached walk.
    const auto cachedChangeling = [&](bool cached) {
        serverrules::setEvalCacheEnabledForTest(cached);
        serverrules::BoardEvalScope scope(game, server.library);
        return changelingOf(bear);
    };
    EXPECT_FALSE(cachedChangeling(false));
    EXPECT_FALSE(cachedChangeling(true)); // the later removal wins either way
    move(players[0], purge, ZoneNames::GRAVE);
    EXPECT_TRUE(cachedChangeling(false));
    EXPECT_TRUE(cachedChangeling(true));
    serverrules::setEvalCacheEnabledForTest(true);
}

TEST_F(RemoveTypesStaticTest, AddAllCreatureTypesGivesANonCreatureNothing)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Relic", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(rock && bear);
    put(players[0], "Test Typeall", ZoneNames::TABLE);
    EXPECT_TRUE(changelingOf(bear));
    EXPECT_FALSE(changelingOf(rock)); // no creature types on a card that is no creature (CR 205.3m)
}

} // namespace
