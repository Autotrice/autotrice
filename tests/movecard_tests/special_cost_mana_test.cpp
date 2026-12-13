/** @file special_cost_mana_test.cpp
 *  @brief F4-S7: restricted mana is judged when it pays for cycling, unearth, foretell and turning a card face up.
 *         Cycling and unearth are activated abilities; foretelling and turning face up are special actions (CR 116),
 *         neither a spell nor an ability. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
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
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"cycler", "Name:Test Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Cycling:1\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:2 R\nTypes:Creature Bird\nPT:2/2\nK:Unearth:1\n"},
    {"foreteller", "Name:Test Foreteller\nManaCost:2 R R\nTypes:Instant\nK:Foretell:R\n"
                   "A:SP$ GainLife | Cost$ 2 R R | Defined$ You | LifeAmount$ 2\n"},
    {"morpher", "Name:Test Morpher\nManaCost:3 U\nTypes:Creature Wizard\nPT:3/3\nK:Morph:1\n"},
    {"actlot", "Name:Test Actlot\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Activated\n"},
    {"spelllot", "Name:Test Spelllot\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell\n"},
    {"uplot", "Name:Test Uplot\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Static.isTurnFaceUp+Creature\n"},
    {"morphlot", "Name:Test Morphlot\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Static.MorphUp\n"},
    {"forelot", "Name:Test Forelot\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Static.Foretelling\n"},
    {"oddlot", "Name:Test Oddlot\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Static.Equip\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cycler", "Test Phoenix", "Test Foreteller", "Test Morpher", "Test Actlot",
                             "Test Spelllot", "Test Uplot", "Test Morphlot", "Test Forelot", "Test Oddlot"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class SpecialCostTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};
    int seats = 2;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 4; ++i) {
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

    void startGame(int count = 2, bool automate = true)
    {
        seats = count;
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = count,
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
        ResponseContainer rc(0);
        for (int i = 0; i < count; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < count; ++i) {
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static int gId(Server_Player *player)
    {
        return ManaTapper::counterIdFor(player, QLatin1Char('G'));
    }
    /// Green mana in the pool counter.
    static int green(Server_Player *player)
    {
        return player->getCounters().value(gId(player))->getCount();
    }
    /// Green mana the ledger holds as restricted.
    static int lotted(Server_Player *player)
    {
        return player->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G')));
    }

    static Response::ResponseCode tapFor(Server_Player *player, const Server_Card *card)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        cmd.add_choice("G");
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static void handSet(Server_Player *player, int value)
    {
        Command_SetCounter cmd;
        cmd.set_counter_id(gId(player));
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCounter(cmd, rc, ges), Response::RespOk);
    }

    static void handInc(Server_Player *player, int delta)
    {
        Command_IncCounter cmd;
        cmd.set_counter_id(gId(player));
        cmd.set_delta(delta);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdIncCounter(cmd, rc, ges), Response::RespOk);
    }


    /// Floats one G as a lot from the artifact called @p name.
    void floatLot(const QString &name)
    {
        ASSERT_EQ(tapFor(players[0], put(players[0], name)), Response::RespOk);
    }

    Response::ResponseCode cycle(Server_Card *card, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone("hand");
        cmd.set_cycle(true);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode unearth(Server_Card *card, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone("grave");
        cmd.set_unearth(true);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    /// Puts the Morpher on the battlefield face down.
    Server_Card *faceDownMorpher()
    {
        Server_Card *card = put(players[0], QStringLiteral("Test Morpher"), ZoneNames::HAND);
        CardToMove move;
        move.set_card_id(card->getId());
        move.set_face_down(true);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::TABLE),
                                       0, 0),
                  Response::RespOk);
        EXPECT_TRUE(card->getFaceDown());
        return card;
    }

    Response::ResponseCode flipUp(Server_Card *card, GameEventStorage &ges)
    {
        Command_FlipCard cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_face_down(false);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        return players[0]->cmdFlipCard(cmd, rc, ges);
    }

    /// Foretells the Foreteller: a face-down move from hand to exile on the owner's turn.
    Server_Card *foretell(GameEventStorage &ges)
    {
        Server_Card *card = put(players[0], QStringLiteral("Test Foreteller"), ZoneNames::HAND);
        CardToMove move;
        move.set_card_id(card->getId());
        move.set_face_down(true);
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::EXILE),
                                       0, 0),
                  Response::RespOk);
        return card;
    }

    static QString refusedText(const GameEventStorage &ges)
    {
        QStringList reasons;
        for (const auto &notice : noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED)) {
            reasons << QString::fromStdString(notice.reason());
        }
        return reasons.join(QStringLiteral("\n"));
    }

    /// Everything the log said, to check a face-down card's name never appears.
    static QString everythingSaid(const GameEventStorage &ges)
    {
        QString text;
        for (const auto *item : ges.getGameEventList()) {
            text += QLatin1Char('\n') + QString::fromStdString(item->getGameEvent().DebugString());
        }
        return text;
    }
};
} // namespace

// ---- cycling and unearth: activated abilities of the card (CR 702.29a, 702.84a) ----

TEST_F(SpecialCostTest, CyclingIsPaidWithActivatedOnlyMana)
{
    startGame();
    floatLot(QStringLiteral("Test Actlot"));
    Server_Card *card = put(players[0], QStringLiteral("Test Cycler"), ZoneNames::HAND);
    ASSERT_EQ(lotted(players[0]), 1);
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges), Response::RespOk) << refusedText(ges).toStdString();
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::CYCLED).size(), 1);
}

TEST_F(SpecialCostTest, CyclingIsNotPaidWithSpellOnlyManaAndSaysWhy)
{
    startGame();
    floatLot(QStringLiteral("Test Spelllot"));
    Server_Card *card = put(players[0], QStringLiteral("Test Cycler"), ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_EQ(cycle(card, ges), Response::RespContextError);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(card->getId()), nullptr) << "not cycled";
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1);
    EXPECT_TRUE(refusedText(ges).contains(QStringLiteral("restricted"))) << refusedText(ges).toStdString();
}

TEST_F(SpecialCostTest, UnearthIsPaidWithActivatedOnlyManaButNotSpellOnly)
{
    startGame();
    floatLot(QStringLiteral("Test Spelllot"));
    Server_Card *card = put(players[0], QStringLiteral("Test Phoenix"), ZoneNames::GRAVE);
    GameEventStorage no;
    EXPECT_EQ(unearth(card, no), Response::RespContextError);
    EXPECT_EQ(lotted(players[0]), 1);
    EXPECT_TRUE(refusedText(no).contains(QStringLiteral("restricted"))) << refusedText(no).toStdString();
    floatLot(QStringLiteral("Test Actlot"));
    GameEventStorage ges;
    ASSERT_EQ(unearth(card, ges), Response::RespOk) << refusedText(ges).toStdString();
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1) << "the spell-only mana is left";
}

TEST_F(SpecialCostTest, MatchingManaPaysBeforeFreeMana)
{
    startGame();
    handInc(players[0], 1); // one free G
    floatLot(QStringLiteral("Test Actlot"));
    Server_Card *card = put(players[0], QStringLiteral("Test Cycler"), ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1) << "the free mana is untouched";
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(SpecialCostTest, UnreadableRestrictionIsNeverAutoPaid)
{
    startGame();
    floatLot(QStringLiteral("Test Oddlot"));
    Server_Card *card = put(players[0], QStringLiteral("Test Cycler"), ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_NE(cycle(card, ges), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1);
}

TEST_F(SpecialCostTest, UndoGivesBackTheManaWithItsRestriction)
{
    startGame();
    floatLot(QStringLiteral("Test Actlot"));
    Server_Card *card = put(players[0], QStringLiteral("Test Cycler"), ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges), Response::RespOk);
    ASSERT_EQ(lotted(players[0]), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1);
    ASSERT_EQ(players[0]->restrictedMana().lots().size(), 1);
    EXPECT_EQ(players[0]->restrictedMana().lots().first().restriction.text(), QStringLiteral("Activated"));
}

// ---- foretell: a special action (CR 702.143a, 116.2h) ----

TEST_F(SpecialCostTest, ForetellIsPaidWithForetellingMana)
{
    startGame();
    floatLot(QStringLiteral("Test Forelot"));
    handInc(players[0], 1);
    GameEventStorage ges;
    foretell(ges);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).size(), 1) << refusedText(ges).toStdString();
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(SpecialCostTest, ForetellNeverEatsActivatedOnlyMana)
{
    startGame();
    floatLot(QStringLiteral("Test Actlot"));
    handInc(players[0], 2);
    GameEventStorage ges;
    foretell(ges);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).size(), 1) << refusedText(ges).toStdString();
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1) << "a special action is not an activated ability";
}

TEST_F(SpecialCostTest, ForetellShortOfUsableManaSaysToPayByHand)
{
    startGame();
    floatLot(QStringLiteral("Test Spelllot"));
    handInc(players[0], 1);
    GameEventStorage ges;
    foretell(ges);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::COST_PAID).isEmpty());
    EXPECT_TRUE(refusedText(ges).contains(QStringLiteral("by hand"))) << refusedText(ges).toStdString();
    EXPECT_EQ(green(players[0]), 2);
    EXPECT_EQ(lotted(players[0]), 1);
    EXPECT_FALSE(everythingSaid(ges).contains(QStringLiteral("Test Foreteller"))) << "the card is face down";
}

// ---- turning a card face up: a special action (CR 116.2b) ----

TEST_F(SpecialCostTest, TurningFaceUpIsPaidWithTurnFaceUpMana)
{
    startGame();
    floatLot(QStringLiteral("Test Uplot"));
    Server_Card *card = faceDownMorpher();
    GameEventStorage ges;
    ASSERT_EQ(flipUp(card, ges), Response::RespOk) << refusedText(ges).toStdString();
    EXPECT_FALSE(card->getFaceDown());
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_TRUE(card->getFaceDown());
    EXPECT_EQ(lotted(players[0]), 1) << "undo returns the mana with its restriction";
}

TEST_F(SpecialCostTest, MorphUpManaPaysForAMorph)
{
    startGame();
    floatLot(QStringLiteral("Test Morphlot"));
    Server_Card *card = faceDownMorpher();
    GameEventStorage ges;
    ASSERT_EQ(flipUp(card, ges), Response::RespOk) << refusedText(ges).toStdString();
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(SpecialCostTest, TurningFaceUpRefusesAbilityAndSpellOnlyManaWithoutNamingTheCard)
{
    startGame();
    floatLot(QStringLiteral("Test Actlot"));
    floatLot(QStringLiteral("Test Spelllot"));
    Server_Card *card = faceDownMorpher();
    GameEventStorage ges;
    EXPECT_EQ(flipUp(card, ges), Response::RespContextError);
    EXPECT_TRUE(card->getFaceDown());
    EXPECT_EQ(green(players[0]), 2);
    EXPECT_EQ(lotted(players[0]), 2);
    EXPECT_TRUE(refusedText(ges).contains(QStringLiteral("restricted"))) << refusedText(ges).toStdString();
    EXPECT_FALSE(everythingSaid(ges).contains(QStringLiteral("Morpher"))) << "the opponent is never told which card";
}

TEST_F(SpecialCostTest, FreeManaTurnsAMorphFaceUp)
{
    startGame();
    handInc(players[0], 1);
    Server_Card *card = faceDownMorpher();
    GameEventStorage ges;
    ASSERT_EQ(flipUp(card, ges), Response::RespOk);
    EXPECT_EQ(green(players[0]), 0);
}
