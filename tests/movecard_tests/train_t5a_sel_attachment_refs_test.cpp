/** @file train_t5a_sel_attachment_refs_test.cpp
 *  @brief T5A-SEL-ATTACHMENT-REFS: the server fills the nested attachment facts that `AttachedTo <selector>`,
 *         `EnchantedBy <selector>`, `EquippedBy <selector>` and `CanEnchantSource` read. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"aura", "Name:Test Nested Aura\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"sword", "Name:Test Nested Sword\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"},
    {"lord", "Name:Test Aura Lord\nManaCost:2 W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.EnchantedBy Aura.YouCtrl | AddPower$ 2 | "
             "Description$ Test.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Nested Aura", "main");
        deck.addCard("Test Nested Sword", "main");
        deck.addCard("Test Aura Lord", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttachmentRefsTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library or hand to @p to (a zone name).
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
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

    Response::ResponseCode attach(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdAttachCard(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        ges.sendToGame(game);
    }
};

TEST_F(AttachmentRefsTest, ServerFillsNestedAttachmentFacts)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Nested Aura", ZoneNames::TABLE);
    ASSERT_TRUE(bear && aura);
    ASSERT_EQ(attach(players[0], aura, bear), Response::RespOk);

    const rules::CardFacts hostFacts = serverrules::factsOf(server.library, bear, true);
    ASSERT_TRUE(hostFacts.attachedCardsKnown);
    ASSERT_EQ(hostFacts.attachedCardFacts.size(), 1);
    EXPECT_TRUE(hostFacts.attachedCardFacts[0]->typesKnown);
    EXPECT_EQ(hostFacts.attachedCardFacts[0]->types.join(QLatin1Char(',')).toStdString(), "Enchantment,Aura");
    EXPECT_TRUE(hostFacts.attachedCardFacts[0]->youControl);
    EXPECT_TRUE(hostFacts.attachedCardFacts[0]->youControlKnown);
    EXPECT_EQ(rules::ValidSelector::parse("Aura.YouCtrl").matches(*hostFacts.attachedCardFacts[0]), rules::Match::Yes);
    EXPECT_EQ(rules::ValidSelector::parse("EnchantedBy Aura.YouCtrl").matches(hostFacts), rules::Match::Yes);
    EXPECT_EQ(rules::ValidSelector::parse("EnchantedBy Aura.OppCtrl").matches(hostFacts), rules::Match::No);
    EXPECT_EQ(rules::ValidSelector::parse("EquippedBy Equipment.YouCtrl").matches(hostFacts), rules::Match::No);

    const rules::CardFacts auraFacts = serverrules::factsOf(server.library, aura, true);
    ASSERT_TRUE(auraFacts.attachedToFacts);
    EXPECT_EQ(rules::ValidSelector::parse("Aura.AttachedTo Creature.YouCtrl").matches(auraFacts), rules::Match::Yes);
    EXPECT_EQ(rules::ValidSelector::parse("Aura.AttachedTo Land").matches(auraFacts), rules::Match::No);
}

TEST_F(AttachmentRefsTest, EquippedByReadsTheEquipment)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *sword = place(players[0], "Test Nested Sword", ZoneNames::TABLE);
    ASSERT_TRUE(bear && sword);
    ASSERT_EQ(attach(players[0], sword, bear), Response::RespOk);
    const rules::CardFacts facts = serverrules::factsOf(server.library, bear, true);
    EXPECT_EQ(rules::ValidSelector::parse("EquippedByValid Equipment.YouCtrl").matches(facts), rules::Match::Yes);
    EXPECT_EQ(rules::ValidSelector::parse("EnchantedBy Aura.YouCtrl").matches(facts), rules::Match::No);
}

TEST_F(AttachmentRefsTest, NestedAffectedStaticPumpsOnlyTheEnchantedCreature)
{
    startGame();
    place(players[0], "Test Aura Lord", ZoneNames::TABLE);
    Server_Card *enchanted = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *plain = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Nested Aura", ZoneNames::TABLE);
    ASSERT_TRUE(enchanted && plain && aura);
    ASSERT_EQ(attach(players[0], aura, enchanted), Response::RespOk);
    recompute();
    EXPECT_EQ(enchanted->getPT(), QString("4/2")) << "enchanted by an Aura you control";
    EXPECT_EQ(plain->getPT(), QString("2/2")) << "no Aura attached";
}

TEST_F(AttachmentRefsTest, CanEnchantSourceReadsTheAurasEnchantKeyword)
{
    startGame();
    Server_Card *aura = place(players[0], "Test Nested Aura", ZoneNames::HAND);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *forest = place(players[0], "Forest", ZoneNames::TABLE);
    ASSERT_TRUE(aura && bear && forest);

    const rules::CardFacts vsCreature = serverrules::factsOf(server.library, aura, true, false, false, bear, true);
    EXPECT_EQ(rules::ValidSelector::parse("Aura.CanEnchantSource").matches(vsCreature), rules::Match::Yes);
    const rules::CardFacts vsLand = serverrules::factsOf(server.library, aura, true, false, false, forest, true);
    EXPECT_EQ(rules::ValidSelector::parse("Aura.CanEnchantSource").matches(vsLand), rules::Match::No);

    const rules::CardFacts creature = serverrules::factsOf(server.library, bear, true, false, false, aura, true);
    EXPECT_EQ(rules::ValidSelector::parse("Creature.CanBeEnchantedBy").matches(creature), rules::Match::Yes);
    const rules::CardFacts land = serverrules::factsOf(server.library, forest, true, false, false, aura, true);
    EXPECT_EQ(rules::ValidSelector::parse("Land.CanBeEnchantedBy").matches(land), rules::Match::No);
}

} // namespace
