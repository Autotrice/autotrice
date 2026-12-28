/** @file prompt_same_card_id_test.cpp
 *  @brief Card ids are only unique per player: a prompt that lists permanents of two players with the same id takes the
 *         one that was picked, not both (#3540). Made-up cards.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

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

constexpr int kPlayers = 3;

const char *kScripts[][2] = {
    {"tapper", "Name:Test Tapper\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigTap\n"
               "SVar:TrigTap:DB$ Tap | ValidTgts$ Creature.OppCtrl\n"},
    {"slayer", "Name:Test Slayer\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigDestroy\n"
               "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Creature.OppCtrl\n"},
    {"twotapper", "Name:Test Two Tapper\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigTap\n"
                  "SVar:TrigTap:DB$ Tap | ValidTgts$ Creature.OppCtrl | TargetMin$ 0 | TargetMax$ 2\n"},
    {"clone", "Name:Test Clone\nManaCost:3\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\n"
              "SVar:DBCopy:DB$ Clone | Choices$ Creature.OppCtrl | SpellDescription$ Enter as a copy.\n"},
    {"aura", "Name:Test Aura\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wolf", "Name:Test Wolf\nManaCost:2 G\nTypes:Creature Wolf\nPT:3/3\n"},
};

/// Every deck has the same shape, so the creature at the same place gets the same id for each player.
std::string makeDeck(const QString &creature)
{
    DeckList deck;
    for (const char *name : {"Test Tapper", "Test Slayer", "Test Two Tapper", "Test Clone", "Test Aura"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard(creature, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PromptSameCardIdTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kPlayers];
    QuietUserInterface *uis[kPlayers] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kPlayers] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < kPlayers; ++i) {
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
                          .maxPlayers = kPlayers,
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
        for (int i = 0; i < kPlayers; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(i == 2 ? "Test Wolf" : "Test Bear"));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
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

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Player 0 attacks player 1 with a Bear while it controls @p watcher; returns the offered trigger.
    Server_Card *attackWith(const QString &watcher)
    {
        put(players[0], watcher, ZoneNames::TABLE);
        game->setActivePhase(5);
        Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(1);
        declare.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges2;
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges2), Response::RespOk);
        return offerOn(players[0]);
    }

    /// A creature of player 1 and one of player 2 with the same card id.
    void putPair()
    {
        bear = put(players[1], "Test Bear", ZoneNames::TABLE);
        wolf = put(players[2], "Test Wolf", ZoneNames::TABLE);
        ASSERT_NE(bear, nullptr);
        ASSERT_NE(wolf, nullptr);
        ASSERT_EQ(bear->getId(), wolf->getId()) << "the test needs two cards that share an id";
    }

    /// Player 0 moves @p name from the hand to its empty battlefield, which asks the "as this enters" questions.
    Server_Card *playFromHand(const QString &name)
    {
        Server_Card *inHand = put(players[0], name, ZoneNames::HAND);
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(0);
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(0);
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        const QList<Server_Card *> table = players[0]->getZones().value(ZoneNames::TABLE)->getCards();
        return table.size() == 1 ? table.first() : nullptr;
    }

    /// Answers the open prompt with the options that stand for @p cards.
    Response::ResponseCode pick(const QList<Server_Card *> &cards)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no prompt is open";
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        for (const Server_Card *card : cards) {
            for (int i = 0; i < pending->spec.options.size(); ++i) {
                const PromptOption &option = pending->spec.options.at(i);
                if (option.cardId == card->getId() && option.playerId == card->getZone()->getPlayer()->getPlayerId()) {
                    cmd->add_option(i);
                }
            }
        }
        EXPECT_EQ(cmd->option_size(), cards.size());
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    void resolveOffer()
    {
        Server_Card *offer = offerOn(players[0]);
        ASSERT_NE(offer, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }

    static bool onTable(const Server_Card *card)
    {
        return card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
    }

    Server_Card *bear = nullptr;
    Server_Card *wolf = nullptr;
};

TEST_F(PromptSameCardIdTest, ATapTriggerTapsOnlyThePickedPermanentAndCanBePickedAgainAfterUndo)
{
    startGame();
    putPair();
    ASSERT_NE(attackWith("Test Tapper"), nullptr);
    resolveOffer();
    ASSERT_EQ(pick({wolf}), Response::RespOk);
    EXPECT_TRUE(wolf->getTapped());
    EXPECT_FALSE(bear->getTapped());

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_FALSE(wolf->getTapped());
    EXPECT_FALSE(bear->getTapped());

    resolveOffer();
    ASSERT_EQ(pick({bear}), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_FALSE(wolf->getTapped());
}

TEST_F(PromptSameCardIdTest, ADestroyTriggerDestroysOnlyThePickedPermanentAndUndoes)
{
    startGame();
    putPair();
    ASSERT_NE(attackWith("Test Slayer"), nullptr);
    resolveOffer();
    ASSERT_EQ(pick({bear}), Response::RespOk);
    EXPECT_FALSE(onTable(bear));
    EXPECT_TRUE(onTable(wolf));

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(onTable(bear));
    EXPECT_TRUE(onTable(wolf));
}

TEST_F(PromptSameCardIdTest, BothPermanentsCanBePickedTogether)
{
    startGame();
    putPair();
    ASSERT_NE(attackWith("Test Two Tapper"), nullptr);
    resolveOffer();
    ASSERT_EQ(pick({bear, wolf}), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(wolf->getTapped());
}

TEST_F(PromptSameCardIdTest, EnteringAsACopyCopiesThePickedPermanent)
{
    for (const QString &picked : {QStringLiteral("Test Bear"), QStringLiteral("Test Wolf")}) {
        delete game;
        game = nullptr;
        startGame();
        putPair();
        Server_Card *clone = playFromHand("Test Clone");
        ASSERT_NE(clone, nullptr);
        ASSERT_EQ(pick({picked == QLatin1String("Test Bear") ? bear : wolf}), Response::RespOk);
        EXPECT_EQ(clone->getCopyOf(), picked);
    }
}

TEST_F(PromptSameCardIdTest, AnAuraThatIsNotCastEnchantsThePickedPermanent)
{
    for (const bool pickWolf : {false, true}) {
        delete game;
        game = nullptr;
        startGame();
        putPair();
        Server_Card *aura = playFromHand("Test Aura");
        ASSERT_NE(aura, nullptr);
        Server_Card *host = pickWolf ? wolf : bear;
        ASSERT_EQ(pick({host}), Response::RespOk);
        EXPECT_EQ(aura->getParentCard(), host);
    }
}

} // namespace
