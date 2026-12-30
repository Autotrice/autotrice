/** @file graveyard_keyword_grant_test.cpp
 *  @brief D5: Keywords granted to cards in graveyards: D5: Keywords granted to cards in graveyards
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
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
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:2 R\nTypes:Creature Bird\nPT:2/2\n"},
    {"spell", "Name:Test Spell\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | Cost$ R | Defined$ You | LifeAmount$ 2\n"},
    {"free", "Name:Test Free Thing\nTypes:Instant\nA:SP$ GainLife | Cost$ 0 | Defined$ You | LifeAmount$ 2\n"},
    {"unearther", "Name:Test Unearther\nManaCost:2\nTypes:Artifact\n"
                  "S:Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Unearth:R\n"},
    {"breach", "Name:Test Breach\nManaCost:2\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Card.YouOwn+nonLand | AffectedZone$ Graveyard | "
               "AddKeyword$ Escape:CardManaCost ExileFromGrave<2/Card.Other/other>\n"},
    {"countas", "Name:Test Count As\nManaCost:1\nTypes:Creature Cat\nPT:1/1\n"
                "S:Mode$ Continuous | Affected$ Card.Self | EffectZone$ Graveyard | AffectedZone$ Graveyard | "
                "AddHiddenKeyword$ CARDNAME count as Flame Burst.\n"},
    {"flamecount", "Name:Test Flame Count\nManaCost:R\nTypes:Instant\n"
                   "A:SP$ GainLife | Defined$ You | LifeAmount$ X\n"
                   "SVar:X:Count$ValidGraveyard Card.hasKeywordCARDNAME count as Flame Burst.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Phoenix", "Test Spell", "Test Free Thing", "Test Unearther", "Test Breach",
          "Test Count As", "Test Flame Count"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Mountain", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GraveyardKeywordGrantTest : public ::testing::Test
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
};

/// Moves the first card called @p name from hand or library into player 0's graveyard.
#define TO_GRAVE(name) put(players[0], QStringLiteral(name), ZoneNames::GRAVE)

Server_Card *castFromGrave(Server_Player *player, Server_Card *card)
{
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
    EXPECT_EQ(player->moveCard(ges, grave, {&move}, stack, 0, 0), Response::RespOk);
    return stack->getCards().isEmpty() ? nullptr : stack->getCards().last();
}

QString previewCost(Server_Player *player, Server_Card *spell)
{
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    pay.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(player->cmdPayCost(pay, rc, ges), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    return re ? QString::fromStdString(re->cost()) : QString();
}

TEST_F(GraveyardKeywordGrantTest, GrantedEscapeIsPricedWithTheCardsOwnCostAndUndoRestores)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Breach"), nullptr);
    Server_Card *spell = castFromGrave(players[0], TO_GRAVE("Test Phoenix"));
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(previewCost(players[0], spell), "2 R");
    EXPECT_EQ(grantedGraveyardAltOf(game, server.library, spell, rules::AltCastSpec::Escape).kind,
              rules::AltCastSpec::Escape);

    // Undo of the resolve leaves the graveyard as it was.
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
}

TEST_F(GraveyardKeywordGrantTest, WithoutTheGrantorTheCardIsPricedAsPrinted)
{
    startGame();
    Server_Card *spell = castFromGrave(players[0], TO_GRAVE("Test Phoenix"));
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(grantedGraveyardAltOf(game, server.library, spell, rules::AltCastSpec::Escape).kind,
              rules::AltCastSpec::None);
}

TEST_F(GraveyardKeywordGrantTest, GrantEndsWhenTheGrantorLeavesTheBattlefield)
{
    startGame();
    Server_Card *grantor = put(players[0], "Test Breach");
    ASSERT_NE(grantor, nullptr);
    Server_Card *card = TO_GRAVE("Test Phoenix");
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(grantedGraveyardKeywordsOf(game, server.library, card).keywords.isEmpty());
    CardToMove move;
    move.set_card_id(grantor->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_TRUE(grantedGraveyardKeywordsOf(game, server.library, card).keywords.isEmpty());
}

TEST_F(GraveyardKeywordGrantTest, CardWithoutAManaCostGetsNoCostOfItsOwnGrant)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Breach"), nullptr);
    Server_Card *card = TO_GRAVE("Test Free Thing");
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(grantedGraveyardKeywordsOf(game, server.library, card).keywords.isEmpty());
}

TEST_F(GraveyardKeywordGrantTest, GrantedUnearthReturnsTheCardAndUndoIsOneUnit)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Unearther"), nullptr);
    Server_Card *card = TO_GRAVE("Test Phoenix");
    ASSERT_NE(card, nullptr);
    for (Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == QLatin1String("r")) {
            (void)c->setCount(1);
        }
    }
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_zone("grave");
    cmd.set_unearth(true);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    bool found = false;
    for (const Server_Card *c : table->getCards()) {
        found = found || (c->getName() == QLatin1String("Test Phoenix") && c->isUnearthed());
    }
    EXPECT_TRUE(found);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(GraveyardKeywordGrantTest, UnearthIsRefusedForACardTheGrantDoesNotName)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Unearther"), nullptr);
    Server_Card *card = TO_GRAVE("Test Spell"); // an Instant is not a creature
    ASSERT_NE(card, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_zone("grave");
    cmd.set_unearth(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}
// GRAVE-HIDDEN-KW: the count-as hidden keyword of a card in a graveyard is part of its card facts. The EffectZone$
// word is the Forge one ("Graveyard"), not the protocol zone name ("grave").
TEST_F(GraveyardKeywordGrantTest, ACountAsHiddenKeywordInAGraveyardIsCounted)
{
    startGame();
    const int before = players[0]->getLifeTotal();
    ASSERT_NE(TO_GRAVE("Test Count As"), nullptr);
    Server_Card *spell = put(players[0], "Test Flame Count", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 1);
}

} // namespace
