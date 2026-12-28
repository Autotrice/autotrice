/** @file keyword_statics_test.cpp
 *  @brief Tests for grantedKeywordsOf: keywords granted by continuous statics, read from the board.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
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

namespace
{

// The shared `RNG_Abstract *rng` is set to this in SetUp and cleared in TearDown.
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
    {"anthem", "Name:Test Anthem\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying & Haste\n"},
    {"self", "Name:Test Selfish\nManaCost:2\nTypes:Creature Cat\nPT:1/1\n"
             "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Vigilance\n"},
    {"charger", "Name:Test Charger\nManaCost:2\nTypes:Creature Cat\nPT:1/1\n"
                "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.attacking | AddKeyword$ Trample\n"},
    {"grower", "Name:Test Grower\nManaCost:2\nTypes:Creature Cat\nPT:1/1\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.counters_GE1_P1P1 | AddKeyword$ Reach\n"},
    {"hive", "Name:Test Hive\nManaCost:2\nTypes:Creature Sliver\nPT:1/1\n"
             "S:Mode$ Continuous | Affected$ Permanent.Sliver | AddKeyword$ Haste\n"},
    {"riotous", "Name:Test Riotous\nManaCost:2 R\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.!token+YouCtrl | AddKeyword$ Riot & Myriad\n"},
    {"aura", "Name:Test Aura\nManaCost:1 W\nTypes:Enchantment Aura\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ Lifelink\n"},
    {"sword", "Name:Test Sword\nManaCost:2\nTypes:Artifact Equipment\n"
              "S:Mode$ Continuous | AffectedDefined$ Equipped | AddKeyword$ First Strike\n"},
    {"bander", "Name:Test Bander\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Banding & Flanking & Afflict:2 & "
               "Bands with other:Creature.Legendary:legendary creatures\n"},
    {"hostward", "Name:Test Hostward\nManaCost:1 W\nTypes:Enchantment Aura\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ "
                 "Protection:Card.Black:black:Card.CardUID_HostCardUID\n"},
    {"phaser", "Name:Test Phaser\nManaCost:1 U\nTypes:Enchantment Aura\n"
               "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ Phasing\n"},
    {"warding", "Name:Test Warding\nManaCost:2 W\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Ward:Sacrifice a creature\n"},
    {"saga", "Name:Test Saga\n"
             "ManaCost:2 W\n"
             "Types:Enchantment Saga\n"},
    {"bombadil", "Name:Test Bombadil\n"
                 "ManaCost:W U B R G\n"
                 "Types:Legendary Creature God\n"
                 "PT:4/4\n"
                 "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Indestructible & Haste | CheckSVar$ X | "
                 "SVarCompare$ GE4\n"
                 "SVar:X:Count$Valid Saga.YouCtrl$CardCounters.LORE\n"},
    {"thrall", "Name:Test Thrall\n"
               "ManaCost:2 B\n"
               "Types:Creature Zombie\n"
               "PT:1/1\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | IsPresent$ Bear.YouCtrl\n"},
    {"banner", "Name:Test Banner\n"
               "ManaCost:2 W\n"
               "Types:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 2 | AddToughness$ 1 | IsPresent$ "
               "Saga.YouCtrl | PresentCompare$ GE2\n"},
    {"lorebanner", "Name:Test Lorebanner\n"
                   "ManaCost:2 W\n"
                   "Types:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | CheckSVar$ X | "
                   "SVarCompare$ GE3\n"
                   "SVar:X:Count$Valid Saga.YouCtrl$CardCounters.LORE\n"},
    {"dimbanner", "Name:Test Dimbanner\n"
                  "ManaCost:2 W\n"
                  "Types:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | CheckSVar$ Missing\n"},
    {"mystery",
     "Name:Test Mystery\n"
     "ManaCost:2 B\n"
     "Types:Creature Zombie\n"
     "PT:1/1\n"
     "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | CheckSVar$ Missing | SVarCompare$ GE1\n"},
    {"dasher", "Name:Test Dasher\n"
               "ManaCost:1 R\n"
               "Types:Creature Elf\n"
               "PT:1/1\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Haste | Condition$ PlayerTurn\n"},
    {"hellbender",
     "Name:Test Hellbender\n"
     "ManaCost:1 R\n"
     "Types:Creature Elf\n"
     "PT:2/2\n"
     "S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 3 | AddToughness$ 1 | Condition$ Hellbent\n"},
    {"halo", "Name:Test Halo\n"
             "ManaCost:2 W\n"
             "Types:Enchantment Aura\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 2 | AddToughness$ 2 | "
             "AddKeyword$ Flying | AddType$ Angel\n"},
    {"nightform", "Name:Test Nightform\nManaCost:2\nTypes:Artifact\n"
                  "S:Mode$ Continuous | AffectedDefined$ Self | Condition$ PlayerTurn | AddType$ Creature & Golem\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"wonder", "Name:Test Wonder\nManaCost:3 U\nTypes:Creature Incarnation\nPT:2/2\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | EffectZone$ Graveyard | AddKeyword$ Flying | "
               "IsPresent$ Forest.YouCtrl\n"},
    {"beacon", "Name:Test Beacon\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | EffectZone$ Exile,Graveyard | AddKeyword$ Reach\n"},
    {"portal", "Name:Test Portal\nTypes:Land\n"
               "S:Mode$ Continuous | EffectZone$ Graveyard | Affected$ Land.YouCtrl | AddAbility$ AddMana\n"
               "SVar:AddMana:AB$ Mana | Cost$ T | Produced$ G\n"},
    // CANT-HAVE-KEYWORD: the Archetype shape, "lose trample and can't have or gain trample".
    {"canttrample", "Name:Test Cant Trample\nManaCost:2 R\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature.OppCtrl | RemoveKeyword$ Trample | CantHaveKeyword$ "
                    "Trample\n"},
    {"cantonfly", "Name:Test Cant Fly\nManaCost:1 U\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature.OppCtrl | CantHaveKeyword$ Flying\n"},
    {"tramplergiver", "Name:Test Trample Giver\nManaCost:2 R\nTypes:Enchantment\n"
                      "S:Mode$ Continuous | Affected$ Creature | AddKeyword$ Trample\n"},
    {"wingiver", "Name:Test Wing Giver\nManaCost:2 U\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying\n"},
    {"trampler", "Name:Test Trampler\nManaCost:1 G\nTypes:Creature Beast\nPT:2/2\nK:Trample\n"},
    // TOP-CARD-GATE: Mul Daya Channelers / Vampire Nocturnus shapes.
    {"topnocturnus", "Name:Test Nocturnus\nManaCost:2 B\nTypes:Creature Vampire\nPT:2/2\n"
                     "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | TopCardOfLibraryIs$ "
                     "Creature\n"},
    {"topgrower", "Name:Test Top Grower\nManaCost:2 G\nTypes:Creature Elf\nPT:1/1\n"
                  "S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 3 | AddToughness$ 3 | TopCardOfLibraryIs$ "
                  "Creature\n"},
    // T8-180: the Mul Daya Channelers shape, a granted mana ability gated on the top card.
    {"topmana", "Name:Test Top Mana\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\n"
                "S:Mode$ Continuous | AffectedDefined$ Self | AddAbility$ AnyMana | TopCardOfLibraryIs$ Land\n"
                "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 2\n"},
    // SHARED-KEYWORDS: the Cairn Wanderer shape.
    {"cairn", "Name:Test Cairn\nManaCost:3 B\nTypes:Creature Shapeshifter\nPT:2/2\n"
              "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying & Trample | SharedKeywordsZone$ "
              "Graveyard | SharedRestrictions$ Creature\n"},
    {"flyer", "Name:Test Flyer\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"stomper", "Name:Test Stomper\nManaCost:2 G\nTypes:Creature Beast\nPT:3/3\nK:Trample\n"},
    {"flyingrock", "Name:Test Flying Rock\nManaCost:2\nTypes:Artifact\nK:Flying\n"},
    // EffectZone$ hosts: an emblem in the command zone, a spell's own stack static and a graveyard static.
    {"rack",
     "Name:Test Rack\nManaCost:2\nTypes:Artifact\n"
     "S:Mode$ Continuous | EffectZone$ Command | Affected$ Card | AffectedZone$ Hand | AddKeyword$ Cycling:2\n"},
    {"braid", "Name:Test Braid\nManaCost:3 R G\nTypes:Sorcery\n"
              "S:Mode$ Continuous | Affected$ Card | AffectedZone$ Stack | EffectZone$ Stack | AddKeyword$ Cascade\n"},
    {"stripper", "Name:Test Stripper\nManaCost:2\nTypes:Artifact\n"
                 "S:Mode$ Continuous | EffectZone$ Command | Affected$ Creature.OppCtrl | RemoveAllAbilities$ True\n"},
    {"graveremover", "Name:Test Grave Remover\nManaCost:1 B\nTypes:Enchantment\n"
                     "S:Mode$ Continuous | EffectZone$ Graveyard | Affected$ Creature.OppCtrl | RemoveKeyword$ "
                     "Trample\n"},
    {"commandbanner", "Name:Test Command Banner\nManaCost:2 W\nTypes:Enchantment\n"
                      "S:Mode$ Continuous | Affected$ Card | AffectedZone$ Command | AddKeyword$ Haste\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear",          "Test Bear",          "Test Anthem",        "Test Selfish",    "Test Charger",
          "Test Grower",        "Test Hive",          "Test Riotous",       "Test Bander",     "Test Hostward",
          "Test Phaser",        "Test Aura",          "Test Aura",          "Test Sword",      "Test Warding",
          "Test Saga",          "Test Saga",          "Test Bombadil",      "Test Thrall",     "Test Banner",
          "Test Mystery",       "Test Lorebanner",    "Test Dimbanner",     "Test Dasher",     "Test Hellbender",
          "Test Halo",          "Test Wonder",        "Test Beacon",        "Test Portal",     "Test Nightform",
          "Test Cant Trample",  "Test Cant Fly",      "Test Trample Giver", "Test Wing Giver", "Test Trampler",
          "Test Nocturnus",     "Test Top Grower",    "Test Top Mana",      "Test Cairn",      "Test Flyer",
          "Test Stomper",       "Test Flying Rock",   "Test Rack",          "Test Braid",      "Test Stripper",
          "Test Grave Remover", "Test Command Banner"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class KeywordStaticsTest : public ::testing::Test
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

    /// Takes the first card called @p name from the library to @p player's hand.
    Server_Card *toHand(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                CardToMove cardMove;
                cardMove.set_card_id(i); // the library addresses cards by position
                const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                           zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// The command zone exists only in commander-rules games; these tests add one to host command-zone statics.
    void addCommandZone(Server_Player *player)
    {
        if (!player->getZones().contains(ZoneNames::COMMAND)) {
            player->addZone(new Server_CardZone(player, ZoneNames::COMMAND, false, ServerInfo_Zone::PublicZone));
        }
    }

    /// Puts @p card on top of @p player's library (index 0 is the top).
    static void toTopOfLibrary(Server_Player *player, Server_Card *card)
    {
        Server_CardZone *from = card->getZone();
        ASSERT_NE(from, nullptr);
        from->removeCard(card);
        player->getZones().value(ZoneNames::DECK)->insertCard(card, 0, 0);
    }
};

TEST_F(KeywordStaticsTest, AnthemGrantsToYourCreaturesOnly)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_TRUE(kw(mine).keywords.isEmpty());
    put(players[0], "Test Anthem", ZoneNames::TABLE);
    const GrantedKeywords got = kw(mine);
    EXPECT_EQ(got.keywords, (QStringList{"Flying", "Haste"}));
    EXPECT_FALSE(got.unknown);
    EXPECT_TRUE(kw(theirs).keywords.isEmpty());
    EXPECT_FALSE(kw(theirs).unknown);
}

TEST_F(KeywordStaticsTest, DisplayedKeywordsAreGrantedShownAndRemovedWithTheSource)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *source = put(players[0], "Test Riotous", ZoneNames::TABLE);
    ServerInfo_Card info;
    bear->getInfo(&info);
    ASSERT_EQ(info.granted_keywords_size(), 2);
    EXPECT_EQ(info.granted_keywords(0), "Riot");
    EXPECT_EQ(info.granted_keywords(1), "Myriad");
    move(players[0], source, ZoneNames::GRAVE);
    ServerInfo_Card after;
    bear->getInfo(&after);
    EXPECT_EQ(after.granted_keywords_size(), 0);
}

TEST_F(KeywordStaticsTest, J2aBandingAndShownTriggerKeywordsAreGrantedAndLeaveWithTheSource)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *source = put(players[0], "Test Bander", ZoneNames::TABLE);
    const QStringList expected{"Banding", "Flanking", "Afflict:2",
                               "Bands with other:Creature.Legendary:legendary creatures"};
    EXPECT_EQ(kw(bear).keywords, expected);
    EXPECT_EQ(combatKeywordsOf(server.library, bear), expected); // server_combat.cpp keeps a banded fight manual
    move(players[0], source, ZoneNames::GRAVE);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).isEmpty());
}

TEST_F(KeywordStaticsTest, J2aProtectionWithTheHostExceptionIsGrantedToTheEnchantedCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Hostward", ZoneNames::TABLE);
    EXPECT_TRUE(kw(bear).keywords.isEmpty()); // not attached yet
    attach(players[0], aura, bear);
    EXPECT_EQ(kw(bear).keywords, (QStringList{"Protection:Card.Black:black:Card.CardUID_HostCardUID"}));
    move(players[0], aura, ZoneNames::GRAVE);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, J2aGrantedPhasingIsSeenByTheCombatKeywordReader)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Phaser", ZoneNames::TABLE);
    attach(players[0], aura, bear);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Phasing")));
    move(players[0], aura, ZoneNames::GRAVE);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Phasing")));
}

TEST_F(KeywordStaticsTest, SelfGrantReachesOnlyItself)
{
    startGame();
    Server_Card *cat = put(players[0], "Test Selfish", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(kw(cat).keywords, (QStringList{"Vigilance"}));
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, SelfWhileAttackingGrantsOnlyWhileAttacking)
{
    startGame();
    Server_Card *cat = put(players[0], "Test Charger", ZoneNames::TABLE);
    EXPECT_TRUE(kw(cat).keywords.isEmpty());
    EXPECT_FALSE(kw(cat).unknown);
    cat->setAttacking(true);
    EXPECT_EQ(kw(cat).keywords, (QStringList{"Trample"}));
}

TEST_F(KeywordStaticsTest, SelfWithCounterGrantsOnceItHasTheCounter)
{
    startGame();
    Server_Card *cat = put(players[0], "Test Grower", ZoneNames::TABLE);
    EXPECT_TRUE(kw(cat).keywords.isEmpty());
    EXPECT_FALSE(kw(cat).unknown); // no counters at all: every counter is known
    ASSERT_TRUE(cat->setCounterWithType(1, QStringLiteral("+1/+1"), 1));
    EXPECT_EQ(kw(cat).keywords, (QStringList{"Reach"}));
}

TEST_F(KeywordStaticsTest, TribalSubtypeGrantReachesOnlyThatType)
{
    startGame();
    Server_Card *sliver = put(players[0], "Test Hive", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(kw(sliver).keywords, (QStringList{"Haste"}));
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, AuraGrantsToItsHostUntilMovedAway)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Aura", ZoneNames::TABLE);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
    attach(players[0], aura, bear);
    EXPECT_EQ(kw(bear).keywords, (QStringList{"Lifelink"}));
    EXPECT_TRUE(kw(other).keywords.isEmpty());
    move(players[0], aura, ZoneNames::GRAVE);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
    // Back on the battlefield, but not attached: grants nothing.
    put(players[0], "Test Aura", ZoneNames::TABLE);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, EquipmentGrantsToTheEquippedCardOnly)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    attach(players[0], sword, other);
    EXPECT_EQ(kw(other).keywords, (QStringList{"First Strike"}));
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
    attach(players[0], sword, bear);
    EXPECT_EQ(kw(bear).keywords, (QStringList{"First Strike"}));
    EXPECT_TRUE(kw(other).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, SeveralSourcesCombineWithoutDuplicates)
{
    startGame();
    Server_Card *cat = put(players[0], "Test Selfish", ZoneNames::TABLE);
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    put(players[0], "Test Anthem", ZoneNames::TABLE);
    attach(players[0], sword, cat);
    QStringList got = kw(cat).keywords;
    got.sort();
    EXPECT_EQ(got, (QStringList{"First Strike", "Flying", "Haste", "Vigilance"}));
}

TEST_F(KeywordStaticsTest, UnsupportedGrantReportsUnknownAndAddsNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Warding", ZoneNames::TABLE);
    const GrantedKeywords got = kw(bear);
    EXPECT_TRUE(got.keywords.isEmpty());
    EXPECT_TRUE(got.unknown);
}

TEST_F(KeywordStaticsTest, FaceDownSourceAndSubjectDoNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *anthem = put(players[0], "Test Anthem", ZoneNames::TABLE);
    EXPECT_FALSE(kw(bear).keywords.isEmpty());
    anthem->setFaceDown(true);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
    EXPECT_FALSE(kw(bear).unknown);
    anthem->setFaceDown(false);
    bear->setFaceDown(true);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, MovingTheSourceAwayRemovesTheGrantOnTheNextCall)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *anthem = put(players[0], "Test Anthem", ZoneNames::TABLE);
    EXPECT_EQ(kw(bear).keywords, (QStringList{"Flying", "Haste"}));
    move(players[0], anthem, ZoneNames::HAND);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, CombatKeywordsIncludeStaticGrantsAndTheirUnknownFlag)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bool unknown = true;
    EXPECT_TRUE(combatKeywordsOf(server.library, bear, &unknown).isEmpty());
    EXPECT_FALSE(unknown);
    Server_Card *anthem = put(players[0], "Test Anthem", ZoneNames::TABLE);
    EXPECT_EQ(combatKeywordsOf(server.library, bear), (QStringList{"Flying", "Haste"}));
    move(players[0], anthem, ZoneNames::HAND);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).isEmpty());
    put(players[0], "Test Warding", ZoneNames::TABLE);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear, &unknown).isEmpty());
    EXPECT_TRUE(unknown);
}

TEST_F(KeywordStaticsTest, GrantsReachTheCardInfoAndFollowTheBoard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *anthem = put(players[0], "Test Anthem", ZoneNames::TABLE);
    ServerInfo_Card info;
    bear->getInfo(&info);
    ASSERT_EQ(info.granted_keywords_size(), 2);
    EXPECT_EQ(info.granted_keywords(0), "Flying");
    EXPECT_EQ(info.granted_keywords(1), "Haste");
    move(players[0], anthem, ZoneNames::HAND);
    ServerInfo_Card after;
    bear->getInfo(&after);
    EXPECT_EQ(after.granted_keywords_size(), 0);
}

TEST_F(KeywordStaticsTest, CounterGateOpensAtFourLoreCountersAmongYourSagas)
{
    startGame();
    Server_Card *god = put(players[0], "Test Bombadil", ZoneNames::TABLE);
    Server_Card *sagaA = put(players[0], "Test Saga", ZoneNames::TABLE);
    Server_Card *sagaB = put(players[0], "Test Saga", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Saga", ZoneNames::TABLE);
    EXPECT_TRUE(sagaA->setCounterByType("lore", 2));
    EXPECT_TRUE(sagaB->setCounterByType("lore", 1));
    EXPECT_TRUE(theirs->setCounterByType("lore", 9)); // an opponent's Saga doesn't count
    GrantedKeywords closed = kw(god);
    EXPECT_TRUE(closed.keywords.isEmpty());
    EXPECT_FALSE(closed.unknown);
    EXPECT_TRUE(sagaB->setCounterByType("lore", 2));
    GrantedKeywords open = kw(god);
    EXPECT_EQ(open.keywords, (QStringList{"Indestructible", "Haste"}));
    EXPECT_FALSE(open.unknown);
    // The count is read again on every call.
    EXPECT_TRUE(sagaA->setCounterByType("lore", 1));
    EXPECT_TRUE(kw(god).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, PresenceGateFollowsTheBoard)
{
    startGame();
    Server_Card *thrall = put(players[0], "Test Thrall", ZoneNames::TABLE);
    EXPECT_TRUE(kw(thrall).keywords.isEmpty());
    EXPECT_FALSE(kw(thrall).unknown);
    put(players[1], "Test Bear", ZoneNames::TABLE); // not yours
    EXPECT_TRUE(kw(thrall).keywords.isEmpty());
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(kw(thrall).keywords, (QStringList{"Flying"}));
    move(players[0], bear, ZoneNames::GRAVE);
    EXPECT_TRUE(kw(thrall).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, GraveyardStaticWorksOnlyFromTheGraveyard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *wonder = put(players[0], "Test Wonder", ZoneNames::TABLE);
    EXPECT_TRUE(kw(bear).keywords.isEmpty()); // on the battlefield the line does nothing
    EXPECT_FALSE(kw(bear).unknown);
    wonder = move(players[0], wonder, ZoneNames::GRAVE);
    EXPECT_EQ(kw(bear).keywords, (QStringList{"Flying"}));
    EXPECT_TRUE(kw(theirs).keywords.isEmpty());
    EXPECT_TRUE(kw(wonder).keywords.isEmpty()); // only permanents are affected
    move(players[0], wonder, ZoneNames::EXILE);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, ExileAndGraveyardListWorksFromBoth)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *beacon = put(players[0], "Test Beacon", ZoneNames::EXILE);
    EXPECT_EQ(kw(bear).keywords, (QStringList{"Reach"}));
    beacon = move(players[0], beacon, ZoneNames::GRAVE);
    EXPECT_EQ(kw(bear).keywords, (QStringList{"Reach"}));
    move(players[0], beacon, ZoneNames::TABLE);
    EXPECT_TRUE(kw(bear).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, GraveyardManaGrantReachesYourLands)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest", ZoneNames::TABLE);
    EXPECT_TRUE(grantedManaOf(game, server.library, forest).lines.isEmpty());
    put(players[0], "Test Portal", ZoneNames::GRAVE);
    EXPECT_EQ(grantedManaOf(game, server.library, forest).lines.size(), 1);
}

TEST_F(KeywordStaticsTest, UnmeasurableGateStaysUnknown)
{
    startGame();
    Server_Card *mystery = put(players[0], "Test Mystery", ZoneNames::TABLE);
    const GrantedKeywords granted = kw(mystery);
    EXPECT_TRUE(granted.keywords.isEmpty());
    EXPECT_TRUE(granted.unknown);
}

TEST_F(KeywordStaticsTest, PtStaticGateCountsTheBoardAndCounters)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Banner", ZoneNames::TABLE);
    put(players[0], "Test Saga", ZoneNames::TABLE);
    const auto recompute = [&]() {
        GameEventStorage ges;
        QSet<const Server_Card *> uncertain;
        recomputePtStatics(game, server.library, ges, &uncertain);
        EXPECT_FALSE(uncertain.contains(bear));
    };
    recompute();
    EXPECT_EQ(bear->getPT(), QString("2/2")); // one Saga: the banner is off
    Server_Card *saga2 = put(players[0], "Test Saga", ZoneNames::TABLE);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("4/3"));
    move(players[0], saga2, ZoneNames::GRAVE);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(KeywordStaticsTest, PtStaticGateCountsCountersOnPermanents)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Lorebanner", ZoneNames::TABLE);
    Server_Card *saga = put(players[0], "Test Saga", ZoneNames::TABLE);
    GameEventStorage ges;
    recomputePtStatics(game, server.library, ges);
    EXPECT_EQ(bear->getPT(), QString("2/2"));
    EXPECT_TRUE(saga->setCounterByType("lore", 3));
    recomputePtStatics(game, server.library, ges);
    EXPECT_EQ(bear->getPT(), QString("3/3"));
    EXPECT_TRUE(saga->setCounterByType("lore", 1));
    recomputePtStatics(game, server.library, ges);
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(KeywordStaticsTest, PtStaticWithAnUnmeasurableGateLeavesTheCardManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Dimbanner", ZoneNames::TABLE);
    GameEventStorage ges;
    QSet<const Server_Card *> uncertain;
    recomputePtStatics(game, server.library, ges, &uncertain);
    EXPECT_TRUE(uncertain.contains(bear));
}

TEST_F(KeywordStaticsTest, PlayerTurnGateFollowsTheActivePlayer)
{
    startGame();
    Server_Card *dasher = put(players[0], "Test Dasher", ZoneNames::TABLE);
    const int mine = players[0]->getPlayerId();
    const int theirs = players[1]->getPlayerId();
    game->setActivePlayer(mine);
    EXPECT_EQ(kw(dasher).keywords, (QStringList{"Haste"}));
    EXPECT_FALSE(kw(dasher).unknown);
    game->setActivePlayer(theirs);
    EXPECT_TRUE(kw(dasher).keywords.isEmpty());
    EXPECT_FALSE(kw(dasher).unknown);
}

TEST_F(KeywordStaticsTest, TypeGrantFollowsItsGate)
{
    startGame();
    Server_Card *card = put(players[0], "Test Nightform", ZoneNames::TABLE);
    game->setActivePlayer(players[0]->getPlayerId());
    EXPECT_EQ(serverrules::grantedTypesOf(server.library, card), (QStringList{"Creature", "Golem"}));
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, card).isEmpty());
}

TEST_F(KeywordStaticsTest, HellbentPtStaticFollowsYourHandSize)
{
    startGame();
    Server_Card *card = put(players[0], "Test Hellbender", ZoneNames::TABLE);
    const auto recompute = [&]() {
        GameEventStorage ges;
        QSet<const Server_Card *> uncertain;
        recomputePtStatics(game, server.library, ges, &uncertain);
        EXPECT_FALSE(uncertain.contains(card));
    };
    const QList<Server_Card *> handCards = zone(players[0], ZoneNames::HAND)->getCards();
    for (Server_Card *inHand : handCards) {
        move(players[0], inHand, ZoneNames::GRAVE);
    }
    recompute();
    EXPECT_EQ(card->getPT(), QString("5/3")); // no cards in hand
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    move(players[0], bear, ZoneNames::HAND);
    recompute();
    EXPECT_EQ(card->getPT(), QString("2/2"));
}

TEST_F(KeywordStaticsTest, AddTypeShareLineWithPtAndKeywordGrant)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *halo = put(players[0], "Test Halo", ZoneNames::TABLE);
    attach(players[0], halo, bear);
    EXPECT_EQ(kw(bear).keywords, (QStringList{"Flying"}));
    GameEventStorage ges;
    QSet<const Server_Card *> uncertain;
    recomputePtStatics(game, server.library, ges, &uncertain);
    EXPECT_EQ(bear->getPT(), QString("4/4"));
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, bear).contains("Angel"));
}

// CANT-HAVE-KEYWORD: "creatures your opponents control lose trample and can't have or gain trample" wins over a grant,
// whatever the order the statics were played in.
TEST_F(KeywordStaticsTest, CantHaveKeywordBeatsEveryGrant)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Trample Giver", ZoneNames::TABLE);
    ASSERT_TRUE(kw(theirs).keywords.contains("Trample"));
    put(players[0], "Test Cant Trample", ZoneNames::TABLE);
    const GrantedKeywords got = kw(theirs);
    EXPECT_FALSE(got.keywords.contains("Trample"));
    EXPECT_FALSE(got.unknown);
    EXPECT_FALSE(combatKeywordsOf(server.library, theirs).contains("Trample"));
}

TEST_F(KeywordStaticsTest, CantHaveKeywordAloneStopsAGrant)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Wing Giver", ZoneNames::TABLE);
    ASSERT_TRUE(kw(theirs).keywords.contains("Flying"));
    put(players[0], "Test Cant Fly", ZoneNames::TABLE); // no RemoveKeyword$ beside it
    EXPECT_FALSE(kw(theirs).keywords.contains("Flying"));
}

TEST_F(KeywordStaticsTest, CantHaveKeywordLineTakesThePrintedKeywordToo)
{
    startGame();
    Server_Card *trampler = put(players[1], "Test Trampler", ZoneNames::TABLE);
    ASSERT_TRUE(combatKeywordsOf(server.library, trampler).contains("Trample"));
    put(players[0], "Test Cant Trample", ZoneNames::TABLE);
    EXPECT_FALSE(combatKeywordsOf(server.library, trampler).contains("Trample"));
}

// TOP-CARD-GATE: "as long as the top card of your library is a creature card".
TEST_F(KeywordStaticsTest, TopCardGateFollowsTheLibraryTop)
{
    startGame();
    put(players[0], "Test Nocturnus", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *creature = toHand(players[0], "Test Bear");
    Server_Card *land = toHand(players[0], "Forest");
    toTopOfLibrary(players[0], creature);
    EXPECT_TRUE(kw(bear).keywords.contains("Flying"));
    toTopOfLibrary(players[0], land);
    EXPECT_FALSE(kw(bear).keywords.contains("Flying"));
}

TEST_F(KeywordStaticsTest, TopCardGateGatesPtStatics)
{
    startGame();
    Server_Card *grower = put(players[0], "Test Top Grower", ZoneNames::TABLE);
    Server_Card *creature = toHand(players[0], "Test Bear");
    Server_Card *land = toHand(players[0], "Forest");
    GameEventStorage ges;
    QSet<const Server_Card *> uncertain;
    toTopOfLibrary(players[0], creature);
    recomputePtStatics(game, server.library, ges, &uncertain);
    EXPECT_EQ(grower->getPT(), QString("4/4"));
    EXPECT_FALSE(uncertain.contains(grower));
    toTopOfLibrary(players[0], land);
    recomputePtStatics(game, server.library, ges, &uncertain);
    EXPECT_EQ(grower->getPT(), QString("1/1"));
}

// T8-180: an AddAbility$ grant with TopCardOfLibraryIs$ is on only while the library top matches.
TEST_F(KeywordStaticsTest, TopCardGateGatesGrantedMana)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Top Mana", ZoneNames::TABLE);
    Server_Card *creature = toHand(players[0], "Test Bear");
    Server_Card *land = toHand(players[0], "Forest");
    toTopOfLibrary(players[0], land);
    const GrantedManaSet on = grantedManaOf(game, server.library, elf);
    EXPECT_FALSE(on.unknown);
    EXPECT_EQ(on.lines.size(), 1);
    toTopOfLibrary(players[0], creature);
    const GrantedManaSet off = grantedManaOf(game, server.library, elf);
    EXPECT_FALSE(off.unknown);
    EXPECT_TRUE(off.lines.isEmpty());
}

// SHARED-KEYWORDS: "as long as a creature card with flying is in a graveyard, CARDNAME has flying".
TEST_F(KeywordStaticsTest, SharedKeywordsComeFromMatchingCardsInTheNamedZone)
{
    startGame();
    Server_Card *cairn = put(players[0], "Test Cairn", ZoneNames::TABLE);
    EXPECT_TRUE(kw(cairn).keywords.isEmpty());
    put(players[0], "Test Flyer", ZoneNames::GRAVE);
    EXPECT_EQ(kw(cairn).keywords, QStringList{"Flying"});
    put(players[0], "Test Stomper", ZoneNames::GRAVE);
    EXPECT_EQ(kw(cairn).keywords, (QStringList{"Flying", "Trample"}));
}

TEST_F(KeywordStaticsTest, SharedRestrictionsFilterTheSharingCards)
{
    startGame();
    Server_Card *cairn = put(players[0], "Test Cairn", ZoneNames::TABLE);
    put(players[0], "Test Flying Rock", ZoneNames::GRAVE); // flying, but not a creature
    EXPECT_TRUE(kw(cairn).keywords.isEmpty());
    put(players[1], "Test Flyer", ZoneNames::GRAVE); // any graveyard, any player
    EXPECT_EQ(kw(cairn).keywords, QStringList{"Flying"});
}

// EffectZone$ is where the line is hosted, not where its affected cards are.
TEST_F(KeywordStaticsTest, CommandHostedStaticGrantsCyclingToHandCards)
{
    startGame();
    addCommandZone(players[0]);
    Server_Card *inHand = toHand(players[0], "Test Bear");
    Server_Card *rack = put(players[0], "Test Rack", ZoneNames::COMMAND);
    EXPECT_TRUE(grantedHandKeywordsOf(game, server.library, inHand).keywords.contains("Cycling:2"));
    move(players[0], rack, ZoneNames::TABLE); // the line only works from the command zone
    EXPECT_TRUE(grantedHandKeywordsOf(game, server.library, inHand).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, StackHostedStaticGrantsCascadeToSpells)
{
    startGame();
    Server_Card *host = put(players[0], "Test Braid", ZoneNames::STACK);
    Server_Card *spell = put(players[0], "Test Bear", ZoneNames::STACK);
    EXPECT_TRUE(grantedStackKeywordsOf(game, server.library, spell).keywords.contains("Cascade"));
    move(players[0], host, ZoneNames::TABLE); // a battlefield host doesn't reach the stack
    EXPECT_TRUE(grantedStackKeywordsOf(game, server.library, spell).keywords.isEmpty());
}

TEST_F(KeywordStaticsTest, CommandHostedStaticRemovesAbilities)
{
    startGame();
    addCommandZone(players[0]);
    Server_Card *theirs = put(players[1], "Test Selfish", ZoneNames::TABLE);
    ASSERT_EQ(kw(theirs).keywords, QStringList{"Vigilance"});
    Server_Card *stripper = put(players[0], "Test Stripper", ZoneNames::COMMAND);
    EXPECT_TRUE(kw(theirs).keywords.isEmpty());
    move(players[0], stripper, ZoneNames::TABLE); // the line only works from the command zone
    EXPECT_EQ(kw(theirs).keywords, QStringList{"Vigilance"});
}

TEST_F(KeywordStaticsTest, GraveyardHostedStaticRemovesAKeyword)
{
    startGame();
    Server_Card *trampler = put(players[1], "Test Trampler", ZoneNames::TABLE);
    ASSERT_TRUE(combatKeywordsOf(server.library, trampler).contains("Trample"));
    put(players[0], "Test Grave Remover", ZoneNames::GRAVE);
    EXPECT_FALSE(combatKeywordsOf(server.library, trampler).contains("Trample"));
}

TEST_F(KeywordStaticsTest, KeywordGrantReachesACardInTheCommandZone)
{
    startGame();
    addCommandZone(players[0]);
    Server_Card *banner = put(players[0], "Test Command Banner", ZoneNames::TABLE);
    Server_Card *inCommand = put(players[0], "Test Bear", ZoneNames::COMMAND);
    EXPECT_TRUE(kw(inCommand).keywords.contains("Haste"));
    move(players[0], banner, ZoneNames::GRAVE);
    EXPECT_TRUE(kw(inCommand).keywords.isEmpty());
}

} // namespace
