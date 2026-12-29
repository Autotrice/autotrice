/** @file t8_155_key_damagedby_selector_across_3_effects_test.cpp
 *  @brief t8-155: Key DamagedBy (selector) across 3 effects: Focused slice tests
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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
    // Scythe of the Wretched shape: the trigger names the creature the Equipment equips.
    {"scythe", "Name:Test Scythe\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:0\n"
               "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
               "ValidCard$ Creature.DamagedBy Equipped | TriggerZones$ Battlefield | Execute$ TrigGain\n"
               "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    // Abattoir Ghoul shape: a bare DamagedBy is the trigger's own source.
    {"drinker", "Name:Test Drinker\nManaCost:2 B\nTypes:Creature Vampire\nPT:2/2\n"
                "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.DamagedBy | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Falling Star shape: the selector is on a TapAll link, not a trigger subject.
    {"quake", "Name:Test Quake\nManaCost:1 R\nTypes:Sorcery\nA:SP$ TapAll | ValidCards$ Creature.DamagedBy\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Scythe", "main");
        deck.addCard("Test Drinker", "main");
        deck.addCard("Test Quake", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8155KeyDamagedbySelectorAcross3EffectsTest : public ::testing::Test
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

    static Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(player->getGame());
        return response;
    }

    static Response::ResponseCode attach(Server_Player *player, Server_Card *equipment, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(equipment->getId());
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdAttachCard(cmd, rc, ges);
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

TEST_F(T8155KeyDamagedbySelectorAcross3EffectsTest, ScytheOffersWhenTheEquippedCreatureDealtTheDamage)
{
    startGame();
    Server_Card *scythe = put(players[0], "Test Scythe");
    Server_Card *equipped = put(players[0], "Test Bear");
    Server_Card *victim = put(players[1], "Test Bear");
    ASSERT_NE(scythe, nullptr);
    ASSERT_NE(equipped, nullptr);
    ASSERT_NE(victim, nullptr);
    ASSERT_EQ(attach(players[0], scythe, equipped), Response::RespOk);
    game->noteDamagedBy({victim->getSerial(), victim->getZoneChanges()},
                        {equipped->getSerial(), equipped->getZoneChanges()});
    ASSERT_EQ(moveCmd(players[1], victim, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(T8155KeyDamagedbySelectorAcross3EffectsTest, ScytheDoesNotOfferForAnUnequippedDamager)
{
    startGame();
    Server_Card *scythe = put(players[0], "Test Scythe");
    Server_Card *equipped = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *victim = put(players[1], "Test Bear");
    ASSERT_NE(scythe, nullptr);
    ASSERT_NE(equipped, nullptr);
    ASSERT_NE(other, nullptr);
    ASSERT_NE(victim, nullptr);
    ASSERT_EQ(attach(players[0], scythe, equipped), Response::RespOk);
    game->noteDamagedBy({victim->getSerial(), victim->getZoneChanges()}, {other->getSerial(), other->getZoneChanges()});
    ASSERT_EQ(moveCmd(players[1], victim, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(T8155KeyDamagedbySelectorAcross3EffectsTest, BareDamagedByIsTheTriggerSource)
{
    startGame();
    Server_Card *drinker = put(players[0], "Test Drinker");
    Server_Card *victim = put(players[1], "Test Bear");
    Server_Card *bystander = put(players[1], "Test Bear");
    ASSERT_NE(drinker, nullptr);
    ASSERT_NE(victim, nullptr);
    ASSERT_NE(bystander, nullptr);
    // The bystander was damaged by someone else, so the drinker's trigger does not offer for it.
    game->noteDamagedBy({bystander->getSerial(), bystander->getZoneChanges()},
                        {victim->getSerial(), victim->getZoneChanges()});
    ASSERT_EQ(moveCmd(players[1], bystander, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    game->noteDamagedBy({victim->getSerial(), victim->getZoneChanges()},
                        {drinker->getSerial(), drinker->getZoneChanges()});
    ASSERT_EQ(moveCmd(players[1], victim, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(T8155KeyDamagedbySelectorAcross3EffectsTest, TapAllReadsTheDamageHistory)
{
    startGame();
    Server_Card *quake = put(players[0], "Test Quake", ZoneNames::STACK);
    Server_Card *victim = put(players[1], "Test Bear");
    Server_Card *bystander = put(players[1], "Test Bear");
    ASSERT_NE(quake, nullptr);
    ASSERT_NE(victim, nullptr);
    ASSERT_NE(bystander, nullptr);
    game->noteDamagedBy({victim->getSerial(), victim->getZoneChanges()}, {quake->getSerial(), quake->getZoneChanges()});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], quake, ges), Response::RespOk);
    EXPECT_TRUE(victim->getTapped());
    EXPECT_FALSE(bystander->getTapped());
}

TEST(ValidSelectorDamagedBy, NestedFormsReadTheDamageSources)
{
    using rules::CardFacts;
    using rules::Match;
    using rules::ValidSelector;
    CardFacts card;
    card.typesKnown = true;
    card.types = {"Creature"};
    card.damagedByKnown = true;
    card.rememberedKnown = true;
    card.isRemembered = true;
    auto source = std::make_shared<CardFacts>();
    source->typesKnown = true;
    source->types = {"Creature"};
    source->isSource = true;
    source->sourceAttachedTo = true;
    source->rememberedKnown = true;
    source->isRemembered = true;
    card.damagedBySources.append(source);

    for (const char *form : {"Creature.DamagedBy", "Creature.DamagedBy Equipped", "Creature.DamagedBy Enchanted",
                             "Creature.DamagedBy RememberedLKI", "Creature.IsRemembered+DamagedBy"}) {
        EXPECT_TRUE(ValidSelector::parse(form).isSupported()) << form;
        EXPECT_EQ(ValidSelector::parse(form).matches(card), Match::Yes) << form;
    }
    // A selector the nested facts can't confirm is a No, never a silent Yes.
    auto stranger = std::make_shared<CardFacts>();
    stranger->typesKnown = true;
    stranger->types = {"Creature"};
    card.damagedBySources = {stranger};
    EXPECT_EQ(ValidSelector::parse("Creature.DamagedBy").matches(card), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.DamagedBy Equipped").matches(card), Match::No);
    // Without this turn's history the question is unanswerable.
    card.damagedByKnown = false;
    EXPECT_EQ(ValidSelector::parse("Creature.DamagedBy").matches(card), Match::Unknown);
}


} // namespace
