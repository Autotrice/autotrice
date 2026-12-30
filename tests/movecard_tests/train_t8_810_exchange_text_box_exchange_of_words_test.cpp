/** @file train_t8_810_exchange_text_box_exchange_of_words_test.cpp
 *  @brief ExchangeTextBox (Exchange of Words): two target creatures swap text boxes for as long as the enchantment
 *         stays. Names, types and printed P/T stay; granted abilities stay; CDAs move with the text box. A form with no
 *         Duration (Deadpool's shape) ends when either creature leaves. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_life_statics.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_text_box_swap.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <QEvent>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

const char *kExchangeOfWords =
    "Name:Test Exchange\nManaCost:1 U U\nTypes:Enchantment\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ DBExchangeText | "
    "TriggerDescription$ x\n"
    "SVar:DBExchangeText:DB$ ExchangeTextBox | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
    "Duration$ AsLongAsInPlay\n";
// The same shape with no Duration: the swap lasts while both creatures stay (the Deadpool form's lifetime).
const char *kExchangeWhileBoth =
    "Name:Test Swapper\nManaCost:1 U U\nTypes:Enchantment\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ DBExchangeText | "
    "TriggerDescription$ x\n"
    "SVar:DBExchangeText:DB$ ExchangeTextBox | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n";

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        for (const rules::AbilitySupport &a : rules::checkSupport(face).abilities) {
            all.append(a.reasons);
        }
    }
    return all;
}

QString exchangeWith(const QString &params)
{
    return QStringLiteral("Name:Test Exchange\nManaCost:1 U U\nTypes:Enchantment\n"
                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                          "Execute$ DBExchangeText | TriggerDescription$ x\n"
                          "SVar:DBExchangeText:DB$ ExchangeTextBox | ") +
           params + QLatin1Char('\n');
}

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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Flier", "Test Brute", "Test Goyf", "Test Exchange", "Test Swapper", "Test Banner",
          "Test Humility", "Test Martyr", "Test Warden", "Test Reaper", "Test Chef"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ExchangeTextBoxTest : public ::testing::Test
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
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("flier", "Name:Test Flier\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\nK:Flying\n");
        server.library.addScript(
            "brute", "Name:Test Brute\nManaCost:3 R\nTypes:Creature Ogre\nPT:4/4\nK:Trample\n"
                     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Ouch | "
                     "TriggerDescription$ At the beginning of your upkeep, you lose 1 life.\n"
                     "SVar:Ouch:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n");
        server.library.addScript(
            "martyr", "Name:Test Martyr\nManaCost:2 B\nTypes:Creature Human\nPT:2/2\n"
                      "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                      "Execute$ Pain | TriggerDescription$ When CARDNAME dies, you lose 1 life.\n"
                      "SVar:Pain:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n");
        server.library.addScript("goyf",
                                 "Name:Test Goyf\nManaCost:1 G\nTypes:Creature Lhurgoyf\nPT:*/1+*\n"
                                 "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 3 | SetToughness$ 4 | "
                                 "Description$ x\n");
        server.library.addScript("warden", "Name:Test Warden\nManaCost:2 W\nTypes:Creature Human\nPT:1/1\n"
                                           "S:Mode$ CantGainLife | ValidPlayer$ Player | Description$ x\n");
        server.library.addScript("reaper", "Name:Test Reaper\nManaCost:2 B\nTypes:Creature Human\nPT:2/2\n"
                                           "T:Mode$ ChangesZoneAll | ValidCards$ Card.Self | Origin$ Battlefield | "
                                           "Destination$ Graveyard | Execute$ Pain | TriggerDescription$ x\n"
                                           "SVar:Pain:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n");
        server.library.addScript(
            "chef", "Name:Test Chef\nManaCost:2 G\nTypes:Creature Human\nPT:1/1\n"
                    "S:Mode$ Continuous | Affected$ Creature.IsCommander+YouOwn | AddReplacementEffect$ Other\n"
                    "SVar:Other:Event$ Moved | ValidCard$ Creature.Other+YouCtrl | ActiveZones$ Battlefield | "
                    "Destination$ Battlefield | ReplaceWith$ ExtraCounter | ReplacementResult$ Updated\n"
                    "SVar:ExtraCounter:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1\n");
        server.library.addScript("exchange", kExchangeOfWords);
        server.library.addScript("swapper", kExchangeWhileBoth);
        server.library.addScript("banner", "Name:Test Banner\nManaCost:2\nTypes:Enchantment\n"
                                           "S:Mode$ Continuous | Affected$ Creature.Bear | AddKeyword$ Haste | "
                                           "Description$ Bears have haste.\n");
        server.library.addScript("humility", "Name:Test Humility\nManaCost:2 W W\nTypes:Enchantment\n");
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
                          .commanderRules = false,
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
    }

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

    static Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    /// Moves a battlefield card to its graveyard through the gated command, so its dies triggers are offered.
    static void dies(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static void leave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::TABLE), {&move},
                                   player->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    /// Casts @p enchantment for player 0 and aims its enter trigger at @p targets; returns after the resolve.
    Server_Card *exchange(const QString &enchantment, const QList<Server_Card *> &targets)
    {
        Server_Card *source = enter(players[0], enchantment);
        Server_Card *offer = offerOn(players[0]);
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return source;
        }
        for (Server_Card *target : targets) {
            EXPECT_EQ(arrow(players[0], offer, target), Response::RespOk);
        }
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);
        return source;
    }

    const rules::CardFace *face(const Server_Card *card) const
    {
        return serverrules::faceOf(server.library, card);
    }

    static bool hasKeyword(const rules::CardFace *f, const QString &keyword)
    {
        return f && f->keywords.contains(keyword);
    }

    bool hasTrigger(const Server_Card *card) const
    {
        const rules::CardFace *f = face(card);
        return f && !f->triggers.isEmpty();
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
};

} // namespace

TEST_F(ExchangeTextBoxTest, exchange_of_words_swaps_abilities_not_types_or_pt)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    ASSERT_NE(flier, nullptr);
    ASSERT_NE(brute, nullptr);
    flier->setPT("1/1");
    brute->setPT("4/4");
    ASSERT_TRUE(hasKeyword(face(flier), "Flying"));
    ASSERT_TRUE(hasKeyword(face(brute), "Trample"));

    exchange("Test Exchange", {flier, brute});

    EXPECT_TRUE(hasKeyword(face(flier), "Trample"));
    EXPECT_FALSE(hasKeyword(face(flier), "Flying"));
    EXPECT_TRUE(hasKeyword(face(brute), "Flying"));
    EXPECT_FALSE(hasKeyword(face(brute), "Trample"));
    EXPECT_TRUE(hasTrigger(flier)) << "the upkeep trigger moved with the text box";
    EXPECT_FALSE(hasTrigger(brute));
    EXPECT_EQ(face(flier)->name, QStringLiteral("Test Flier"));
    EXPECT_EQ(face(flier)->types, rules::CardFace(*face(flier)).types);
    EXPECT_TRUE(face(flier)->types.contains(QStringLiteral("Bird")));
    EXPECT_TRUE(face(brute)->types.contains(QStringLiteral("Ogre")));
    EXPECT_EQ(face(flier)->pt, QStringLiteral("1/1"));
    EXPECT_EQ(face(brute)->pt, QStringLiteral("4/4"));
    recompute();
    EXPECT_EQ(flier->getPT(), QStringLiteral("1/1"));
    EXPECT_EQ(brute->getPT(), QStringLiteral("4/4"));
}

TEST_F(ExchangeTextBoxTest, a_received_text_box_grants_its_enters_with_counters_line)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE)->setCommander(true);
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *chef = put(players[0], "Test Chef", ZoneNames::TABLE);
    const auto plusCounters = [](const Server_Card *card) {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("P1P1")), 0);
    };
    exchange("Test Exchange", {flier, chef});
    leave(players[0], chef); // the exchange lasts as long as the enchantment, so the Flier keeps the text box
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], bear), Response::RespOk);
    EXPECT_EQ(plusCounters(bear), 1) << "no permanent's printed text has the line any more, only the received one";
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_leaves_granted_abilities_alone)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    recompute();
    ASSERT_TRUE(grantedKeywordsOf(game, server.library, bear).keywords.contains("Haste"));

    exchange("Test Exchange", {bear, brute});

    EXPECT_TRUE(hasKeyword(face(bear), "Trample"));
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, bear).keywords.contains("Haste"))
        << "the Banner's grant stays with the Bear";
    EXPECT_FALSE(grantedKeywordsOf(game, server.library, brute).keywords.contains("Haste"));
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_swapped_keywords_apply_to_combat_keywords)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    ASSERT_TRUE(combatKeywordsOf(server.library, flier).contains("Flying"));

    exchange("Test Exchange", {flier, brute});

    EXPECT_TRUE(combatKeywordsOf(server.library, flier).contains("Trample"));
    EXPECT_FALSE(combatKeywordsOf(server.library, flier).contains("Flying"));
    EXPECT_TRUE(combatKeywordsOf(server.library, brute).contains("Flying"));
    EXPECT_FALSE(combatKeywordsOf(server.library, brute).contains("Trample"));
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_survives_a_change_of_controller)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    exchange("Test Exchange", {flier, brute});
    ASSERT_TRUE(hasKeyword(face(flier), "Trample"));

    CardToMove move;
    move.set_card_id(flier->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[1]->getZones().value(ZoneNames::TABLE), 0, 0),
              Response::RespOk);

    EXPECT_EQ(flier->getZone()->getPlayer(), players[1]);
    EXPECT_TRUE(hasKeyword(face(flier), "Trample")) << "a new controller doesn't end the exchange";
    EXPECT_FALSE(hasKeyword(face(flier), "Flying"));
    EXPECT_TRUE(hasKeyword(face(brute), "Flying"));
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_chained_exchange_uses_current_text)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    exchange("Test Exchange", {flier, brute});
    ASSERT_TRUE(hasKeyword(face(flier), "Trample"));

    exchange("Test Exchange", {flier, bear});

    EXPECT_TRUE(hasKeyword(face(bear), "Trample")) << "the Bear gets the Flier's current text box, the Brute's";
    EXPECT_FALSE(hasKeyword(face(bear), "Flying"));
    EXPECT_FALSE(hasKeyword(face(flier), "Trample"));
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_chained_exchange_stores_the_received_printed_face)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    exchange("Test Exchange", {flier, brute});
    exchange("Test Exchange", {flier, bear});

    ASSERT_EQ(game->textBoxSwaps().size(), 2);
    const TextBoxSwap &second = game->textBoxSwaps().last();
    const rules::CardFace *forBear = second.serialA == bear->getSerial() ? second.facesForA : second.facesForB;
    ASSERT_NE(forBear, nullptr);
    EXPECT_EQ(forBear->name, QStringLiteral("Test Brute")) << "the Bear's triggers are looked up under the Brute";
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_received_static_applies_to_a_vanilla_creature)
{
    startGame();
    Server_Card *warden = put(players[0], "Test Warden", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    exchange("Test Exchange", {warden, bear});
    EXPECT_FALSE(serverrules::canGainLife(players[0])) << "the Bear holds the Warden's static";
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_ends_when_enchantment_leaves)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    Server_Card *source = exchange("Test Exchange", {flier, brute});
    ASSERT_TRUE(hasKeyword(face(flier), "Trample"));

    leave(players[0], source);

    EXPECT_TRUE(hasKeyword(face(flier), "Flying"));
    EXPECT_FALSE(hasKeyword(face(flier), "Trample"));
    EXPECT_TRUE(hasKeyword(face(brute), "Trample"));
    EXPECT_FALSE(hasKeyword(face(brute), "Flying"));
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_survivor_keeps_swapped_text_when_partner_leaves)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    Server_Card *source = exchange("Test Exchange", {flier, brute});

    leave(players[1], brute);

    EXPECT_TRUE(hasKeyword(face(flier), "Trample")) << "the Flier keeps the Brute's text box";
    EXPECT_FALSE(hasKeyword(face(flier), "Flying"));
    leave(players[0], source);
    EXPECT_TRUE(hasKeyword(face(flier), "Flying")) << "it regains its own text when the enchantment leaves";
}

TEST_F(ExchangeTextBoxTest, deadpool_swap_ends_when_either_creature_leaves)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    Server_Card *source = exchange("Test Swapper", {flier, brute});
    ASSERT_TRUE(hasKeyword(face(flier), "Trample"));
    ASSERT_NE(source, nullptr);

    leave(players[1], brute);

    EXPECT_TRUE(hasKeyword(face(flier), "Flying")) << "the survivor regains its own text";
    EXPECT_FALSE(hasKeyword(face(flier), "Trample"));
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_swapped_trigger_fires_for_new_holder)
{
    startGame();
    Server_Card *brute = put(players[0], "Test Brute", ZoneNames::TABLE);
    Server_Card *flier = put(players[1], "Test Flier", ZoneNames::TABLE);
    ASSERT_NE(flier, nullptr);
    exchange("Test Exchange", {flier, brute});

    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1);
    EXPECT_NE(offerOn(players[1]), nullptr) << "the Flier's controller gets the Brute's upkeep trigger";
    EXPECT_EQ(offerOn(players[0]), nullptr);
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_swapped_dies_trigger_fires_for_new_holder_only)
{
    startGame();
    Server_Card *martyr = put(players[0], "Test Martyr", ZoneNames::TABLE);
    Server_Card *flier = put(players[1], "Test Flier", ZoneNames::TABLE);
    ASSERT_NE(martyr, nullptr);
    ASSERT_NE(flier, nullptr);
    exchange("Test Exchange", {martyr, flier});

    dies(players[1], flier);
    EXPECT_NE(offerOn(players[1]), nullptr) << "the Flier now has the Martyr's dies trigger";
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_creature_that_lost_dies_trigger_does_not_fire)
{
    startGame();
    Server_Card *martyr = put(players[0], "Test Martyr", ZoneNames::TABLE);
    Server_Card *flier = put(players[1], "Test Flier", ZoneNames::TABLE);
    ASSERT_NE(martyr, nullptr);
    ASSERT_NE(flier, nullptr);
    exchange("Test Exchange", {martyr, flier});

    dies(players[0], martyr);
    EXPECT_EQ(offerOn(players[0]), nullptr) << "the Martyr gave its dies trigger away";
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_undo_restores_text)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    Server_Card *source = enter(players[0], "Test Exchange");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_NE(source, nullptr);
    ASSERT_EQ(arrow(players[0], offer, flier), Response::RespOk);
    ASSERT_EQ(arrow(players[0], offer, brute), Response::RespOk);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_TRUE(hasKeyword(face(flier), "Trample"));

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);

    EXPECT_TRUE(hasKeyword(face(flier), "Flying"));
    EXPECT_FALSE(hasKeyword(face(flier), "Trample"));
    EXPECT_TRUE(hasKeyword(face(brute), "Trample"));
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_illegal_second_target_no_swap)
{
    startGame();
    Server_Card *flier = put(players[0], "Test Flier", ZoneNames::TABLE);
    Server_Card *brute = put(players[1], "Test Brute", ZoneNames::TABLE);
    Server_Card *source = enter(players[0], "Test Exchange");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_NE(source, nullptr);
    ASSERT_EQ(arrow(players[0], offer, flier), Response::RespOk);
    ASSERT_EQ(arrow(players[0], offer, brute), Response::RespOk);
    leave(players[1], brute);

    resolve(players[0], offer);

    EXPECT_TRUE(hasKeyword(face(flier), "Flying"));
    EXPECT_FALSE(hasKeyword(face(flier), "Trample")) << "one legal target: nothing to exchange with";
}

TEST_F(ExchangeTextBoxTest, exchange_of_words_moves_cda_keeps_printed_pt)
{
    startGame();
    Server_Card *goyf = put(players[0], "Test Goyf", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(goyf, nullptr);
    bear->setPT("2/2");
    recompute();
    ASSERT_EQ(goyf->getPT(), QStringLiteral("3/4"));
    ASSERT_EQ(bear->getPT(), QStringLiteral("2/2"));

    exchange("Test Exchange", {goyf, bear});
    recompute();

    EXPECT_EQ(bear->getPT(), QStringLiteral("3/4")) << "the CDA moved with the text box";
    EXPECT_NE(goyf->getPT(), QStringLiteral("3/4"));
    EXPECT_EQ(face(goyf)->pt, QStringLiteral("*/1+*")) << "the printed P/T box stays";
}

/// The combined face is cached by address. A new face at an old address must not bring back the old text box.
TEST_F(ExchangeTextBoxTest, a_new_text_box_at_an_old_address_is_read)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    rules::CardFace received;
    received.statics = {rules::ScriptAbility::parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1")};
    TextBoxSwap swap;
    swap.id = 1;
    swap.serialA = bear->getSerial();
    swap.zoneChangesA = bear->getZoneChanges();
    swap.facesForA = &received;
    game->textBoxSwaps().append(swap);
    ASSERT_EQ(face(bear)->statics.size(), 1);
    ASSERT_EQ(face(bear)->statics.first().param("AddPower"), QStringLiteral("1"));

    received.statics = {rules::ScriptAbility::parse("Mode$ Continuous | Affected$ Card.Self | AddPower$ 2")};
    ASSERT_EQ(face(bear)->statics.size(), 1);
    EXPECT_EQ(face(bear)->statics.first().param("AddPower"), QStringLiteral("2"));
    game->textBoxSwaps().clear();
}

TEST_F(ExchangeTextBoxTest, departed_holder_sees_the_swapped_text_while_the_swap_is_live)
{
    startGame();
    Server_Card *reaper = put(players[0], "Test Reaper", ZoneNames::TABLE);
    Server_Card *flier = put(players[1], "Test Flier", ZoneNames::TABLE);
    exchange("Test Exchange", {reaper, flier});

    dies(players[1], flier);
    EXPECT_NE(offerOn(players[1]), nullptr) << "control: the Flier read the Reaper's leaves-trigger when it left";
}

TEST_F(ExchangeTextBoxTest, departed_holder_ignores_an_exchange_whose_source_left_in_an_earlier_command)
{
    startGame();
    Server_Card *reaper = put(players[0], "Test Reaper", ZoneNames::TABLE);
    Server_Card *flier = put(players[1], "Test Flier", ZoneNames::TABLE);
    Server_Card *source = exchange("Test Exchange", {reaper, flier});
    dies(players[0], source);
    ASSERT_TRUE(hasKeyword(face(flier), "Flying")) << "the swap ended with its source";

    dies(players[1], flier);
    EXPECT_EQ(offerOn(players[1]), nullptr) << "a swap that ended turns ago must not count again";
}

TEST_F(ExchangeTextBoxTest, departed_holder_ignores_a_partner_that_left_in_an_earlier_command)
{
    startGame();
    Server_Card *reaper = put(players[0], "Test Reaper", ZoneNames::TABLE);
    Server_Card *flier = put(players[1], "Test Flier", ZoneNames::TABLE);
    exchange("Test Swapper", {reaper, flier});
    dies(players[0], reaper);
    ASSERT_TRUE(hasKeyword(face(flier), "Flying")) << "the swap ended when either creature left";
    ASSERT_EQ(offerOn(players[1]), nullptr);

    dies(players[1], flier);
    EXPECT_EQ(offerOn(players[1]), nullptr) << "a swap that ended in an earlier command must not count again";
}

TEST_F(ExchangeTextBoxTest, departed_holder_survives_a_deleted_token_partner)
{
    startGame();
    ResponseContainer rc(0);
    GameEventStorage setup;
    Command_CreateToken tokenCmd;
    tokenCmd.set_zone(ZoneNames::TABLE);
    tokenCmd.set_card_name("Test Reaper");
    tokenCmd.set_pt("2/2");
    tokenCmd.set_destroy_on_zone_change(true);
    ASSERT_EQ(players[0]->cmdCreateToken(tokenCmd, rc, setup), Response::RespOk);
    Server_Card *token = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    Server_Card *flier = put(players[1], "Test Flier", ZoneNames::TABLE);
    exchange("Test Swapper", {token, flier});

    dies(players[0], token); // the token is deleted on the way to the graveyard
    ASSERT_EQ(offerOn(players[1]), nullptr);
    dies(players[1], flier);
    EXPECT_EQ(offerOn(players[1]), nullptr) << "the deleted token is never read; the swap is long over";
}

// #4643: a swap that lasts for its source outlives a token partner. When the token is deleted, the survivor leaving
// must still find its swap by stored serial: nothing the swap recorded is dereferenced (the token's memory is gone).
TEST_F(ExchangeTextBoxTest, source_tied_swap_outlives_a_deleted_token_partner_by_serial)
{
    int argc = 1;
    char name[] = "exchange_text_box_test";
    char *argv[] = {name, nullptr};
    QCoreApplication app(argc, argv); // deleteLater is only carried out while there is one
    startGame();
    ResponseContainer rc(0);
    GameEventStorage setup;
    Command_CreateToken tokenCmd;
    tokenCmd.set_zone(ZoneNames::TABLE);
    tokenCmd.set_card_name("Test Reaper");
    tokenCmd.set_pt("2/2");
    tokenCmd.set_destroy_on_zone_change(true);
    ASSERT_EQ(players[0]->cmdCreateToken(tokenCmd, rc, setup), Response::RespOk);
    QPointer<Server_Card> token = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    Server_Card *flier = put(players[1], "Test Flier", ZoneNames::TABLE);
    const quintptr tokenSerial = token->getSerial();
    const quintptr flierSerial = flier->getSerial();
    exchange("Test Exchange", {token, flier});
    ASSERT_EQ(game->textBoxSwaps().size(), 1);
    const TextBoxSwap &swap = game->textBoxSwaps().first();
    EXPECT_TRUE((swap.serialA == tokenSerial && swap.serialB == flierSerial) ||
                (swap.serialA == flierSerial && swap.serialB == tokenSerial))
        << "the swap holds both permanents by serial";
    EXPECT_NE(swap.sourceSerial, quintptr(0)) << "Duration$ AsLongAsInPlay: tied to the enchantment";

    // A token leaving the battlefield ceases to exist. With no undo history left to name it, it is deleted, not
    // parked; it is moved directly so no new command snapshot holds it either.
    game->clearResolveHistory();
    {
        CardToMove move;
        move.set_card_id(token->getId());
        GameEventStorage ges;
        Server_CardZone *from = token->getZone();
        ASSERT_EQ(players[0]->moveCard(ges, from, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        game->offerTriggers(ges);
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    ASSERT_TRUE(token.isNull()) << "the token is really gone";
    ASSERT_EQ(offerOn(players[1]), nullptr);
    ASSERT_EQ(game->textBoxSwaps().size(), 1) << "the swap lasts while the enchantment stays";

    dies(players[1], flier);
    EXPECT_NE(offerOn(players[1]), nullptr) << "the Flier still read the Reaper's leaves-trigger when it left";
}

TEST_F(ExchangeTextBoxTest, a_conceded_players_permanent_does_not_keep_a_swap_alive)
{
    startGame();
    Server_Card *reaper = put(players[0], "Test Reaper", ZoneNames::TABLE);
    Server_Card *flier = put(players[1], "Test Flier", ZoneNames::TABLE);
    exchange("Test Swapper", {reaper, flier});
    ASSERT_FALSE(hasKeyword(face(flier), "Flying"));

    players[0]->setConceded(true);
    recompute();

    EXPECT_TRUE(hasKeyword(face(flier), "Flying")) << "the partner's controller conceded: its permanents are gone";
}

TEST(ExchangeTextBoxSupport, ExchangeOfWordsIsSupported)
{
    const QStringList reasons = faceReasons(QString::fromLatin1(kExchangeOfWords));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(ExchangeTextBoxSupport, OtherShapesStayManual)
{
    EXPECT_FALSE(faceReasons(exchangeWith("Defined$ Self & ChosenCard")).isEmpty());
    EXPECT_FALSE(faceReasons(exchangeWith("ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 1")).isEmpty());
    EXPECT_FALSE(faceReasons(exchangeWith("ValidTgts$ Land | TargetMin$ 2 | TargetMax$ 2")).isEmpty());
    EXPECT_FALSE(
        faceReasons(exchangeWith("ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | Duration$ EndOfTurn")).isEmpty());
}
