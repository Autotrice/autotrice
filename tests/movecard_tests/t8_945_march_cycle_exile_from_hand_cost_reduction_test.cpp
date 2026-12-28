/** @file t8_945_march_cycle_exile_from_hand_cost_reduction_test.cpp
 *  @brief The March cycle (Swirling Mist, Otherworldly Light, ...): "you may exile any number of <colour> cards from
 * your hand as an additional cost; this spell costs {2} less for each card exiled this way" (CR 601.2f).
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library; the fixture assigns it in SetUp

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

const char *kMarchShared =
    "S:Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Cost$ ExileFromHand<Y/Card.%1/%2 cards> | EffectZone$ "
    "All\n"
    "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ Z | EffectZone$ All | Relative$ True | "
    "Secondary$ True\n"
    "SVar:X:Count$xPaid\nSVar:Y:SVar$Exiled\nSVar:Z:SVar$Y/Times.2\nSVar:Exiled:Number$0\n";

QString march(const QString &name, const QString &cost, const QString &line, const QString &color)
{
    return QStringLiteral("Name:%1\nManaCost:%2\nTypes:Instant\n%3\n").arg(name, cost, line) +
           QString::fromLatin1(kMarchShared).arg(color, color.toLower());
}

const QString kMist =
    march(QStringLiteral("Test March of Swirling Mist"),
          QStringLiteral("X U"),
          QStringLiteral("A:SP$ Phases | AnnounceTitle$ how many blue cards to exile | Announce$ Exiled | ValidTgts$ "
                         "Creature | TgtPrompt$ Select up to X target creatures | TargetMin$ 0 | TargetMax$ X"),
          QStringLiteral("Blue"));
const QString kLight =
    march(QStringLiteral("Test March of Otherworldly Light"),
          QStringLiteral("X W"),
          QStringLiteral("A:SP$ ChangeZone | AnnounceTitle$ how many white cards to exile | Announce$ Exiled | "
                         "Origin$ Battlefield | Destination$ Exile | ValidTgts$ Artifact.cmcLEX,Creature.cmcLEX | "
                         "TgtPrompt$ Select target"),
          QStringLiteral("White"));
const QString kJoy =
    march(QStringLiteral("Test March of Reckless Joy"),
          QStringLiteral("X R"),
          QStringLiteral("A:SP$ Dig | AnnounceTitle$ how many red cards to exile | Announce$ Exiled | Defined$ You | "
                         "DigNum$ X | ChangeNum$ All | DestinationZone$ Exile"),
          QStringLiteral("Red"));
const QString kLife =
    march(QStringLiteral("Test March of Burgeoning Life"),
          QStringLiteral("X G"),
          QStringLiteral("A:SP$ TargetOnly | AnnounceTitle$ how many green cards to exile | Announce$ Exiled | "
                         "ValidTgts$ Creature.cmcLTX | TgtPrompt$ Choose target creature"),
          QStringLiteral("Green"));
const QString kSorrow =
    march(QStringLiteral("Test March of Wretched Sorrow"),
          QStringLiteral("X B"),
          QStringLiteral("A:SP$ DealDamage | AnnounceTitle$ how many black cards to exile | Announce$ Exiled | "
                         "ValidTgts$ Creature,Planeswalker | TgtPrompt$ Select target | NumDmg$ X"),
          QStringLiteral("Black"));

const char *kScripts[][2] = {
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"blue", "Name:Test Blue Card\nManaCost:U\nTypes:Sorcery\n"},
    {"red", "Name:Test Red Card\nManaCost:R\nTypes:Sorcery\n"},
    {"trinisphere",
     "Name:Test Trinisphere\nManaCost:3\nTypes:Artifact\n"
     "S:Mode$ SetCost | ValidCard$ Card | Type$ Spell | Amount$ 3 | RaiseTo$ True | IsPresent$ Card.Self+untapped\n"},
    {"filler", "Name:Test Filler\nManaCost:0\nTypes:Sorcery\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test March of Swirling Mist", "Test March of Otherworldly Light"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    deck.addCard("Test Trinisphere", "main");
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Blue Card", "main");
        deck.addCard("Test Red Card", "main");
    }
    for (int i = 0; i < 16; ++i) {
        deck.addCard("Test Filler", "main");
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
};

struct Pay
{
    bool preview = false;
    int x = -1;         ///< -1: no X sent
    QList<int> sources; ///< card ids tapped for mana (ability 0)
    QList<int> picks;   ///< card ids sent as count picks (ability kConvokeAbilityIndex)
};

class MarchCycleTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const QString &text : {kMist, kLight, kJoy, kLife, kSorrow}) {
            server.library.addScript(text.section(QLatin1Char('\n'), 0, 0).mid(5), text);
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

    static QList<Server_Card *> putMany(Server_Player *player, const QString &name, const char *to, int count)
    {
        QList<Server_Card *> result;
        for (int i = 0; i < count; ++i) {
            result.append(put(player, name, to));
        }
        return result;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static QString zoneName(const Server_Card *card)
    {
        return card && card->getZone() ? card->getZone()->getName() : QString();
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.x >= 0) {
            cmd.set_x(p.x);
        }
        for (const int id : p.sources) {
            auto *source = cmd.add_sources();
            source->set_card_id(id);
        }
        for (const int id : p.picks) {
            auto *source = cmd.add_sources();
            source->set_card_id(id);
            source->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    /// Answers the open prompt with the options whose card ids are @p ids.
    void answerWith(Server_Player *player, const QList<int> &ids)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        for (int i = 0; i < prompt->spec.options.size(); ++i) {
            if (ids.contains(prompt->spec.options[i].cardId)) {
                cmd.add_option(i);
            }
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

static QList<int> idsOf(const QList<Server_Card *> &cards)
{
    QList<int> ids;
    for (const Server_Card *card : cards) {
        ids << card->getId();
    }
    return ids;
}

/// Sends the hand away so the test controls exactly what it holds.
static void emptyHand(Server_Player *player)
{
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
    for (Server_Card *card : hand->getCards()) {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        player->moveCard(ges, hand, {&move}, grave, 0, 0);
    }
}

/// Puts a card called @p name from the library into the hand.
static Server_Card *drawNamed(Server_Player *player, const QString &name)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == name) {
            const int id = cards[i]->getId();
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            player->moveCard(ges, deck, {&move}, hand, 0, 0);
            return hand->getCard(id);
        }
    }
    ADD_FAILURE() << "no " << name.toStdString();
    return nullptr;
}

static QStringList reasonsOf(const rules::CardScriptLibrary &library, const QString &name)
{
    const auto found = library.find(name);
    if (!found || found.script->faces.isEmpty()) {
        return {QStringLiteral("no script")};
    }
    const rules::FaceSupport support = rules::checkSupport(found.script->faces[0]);
    QStringList all = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        all += ability.reasons;
    }
    return all;
}

TEST_F(MarchCycleTest, TheFiveMarchesNoLongerReportAnnounceOrRelativeReasons)
{
    for (const char *name :
         {"Test March of Swirling Mist", "Test March of Otherworldly Light", "Test March of Reckless Joy",
          "Test March of Burgeoning Life", "Test March of Wretched Sorrow"}) {
        for (const QString &reason : reasonsOf(server.library, QString::fromLatin1(name))) {
            EXPECT_FALSE(reason.contains(QLatin1String(".Announce"))) << name << ": " << reason.toStdString();
            EXPECT_FALSE(reason.contains(QLatin1String("cond:Relative"))) << name << ": " << reason.toStdString();
        }
    }
}

TEST_F(MarchCycleTest, TheFiveMarchesHaveNoKeywordGapOrReason)
{
    for (const char *name :
         {"Test March of Swirling Mist", "Test March of Otherworldly Light", "Test March of Reckless Joy",
          "Test March of Burgeoning Life", "Test March of Wretched Sorrow"}) {
        const auto found = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(found) << name;
        const rules::CardFace &face = found.script->faces[0];
        const rules::FaceSupport support = rules::checkSupport(face);
        EXPECT_TRUE(support.vetoReasons.isEmpty()) << name;
        for (const rules::AbilitySupport &ability : support.abilities) {
            EXPECT_TRUE(ability.reasons.isEmpty()) << name << ": " << ability.reasons.join(", ").toStdString();
        }
        for (const rules::KeywordGap &gap : rules::keywordGaps(face, support)) {
            ADD_FAILURE() << name << ": " << gap.sentence.toStdString();
        }
    }
}

TEST_F(MarchCycleTest, TheDiscountComesBeforeTrinisphereMinimum)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    ASSERT_NE(put(players[1], "Test Trinisphere", ZoneNames::TABLE), nullptr);
    Server_Card *spell = put(p, "Test March of Swirling Mist", ZoneNames::STACK);
    Server_Card *blue = drawNamed(p, QStringLiteral("Test Blue Card"));
    Server_Card *island = put(p, "Island");
    ASSERT_TRUE(spell && blue && island);
    // X = 2 is {2}{U}; the exile takes it to {U}, Trinisphere lifts it back to three: one Island is not enough.
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.x = 2, .sources = {island->getId()}, .picks = {blue->getId()}});
    EXPECT_FALSE(paid.code == Response::RespOk && paid.response.paid());
    EXPECT_EQ(zoneName(blue), ZoneNames::HAND);
    EXPECT_FALSE(island->getTapped());
}

TEST_F(MarchCycleTest, ExilingNoCardsPaysTheFullCost)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    Server_Card *spell = put(p, "Test March of Swirling Mist", ZoneNames::STACK);
    const QList<Server_Card *> islands = putMany(p, "Island", ZoneNames::TABLE, 3);
    ASSERT_TRUE(spell);
    GameEventStorage ges;
    // X = 2: {2}{U} needs all three islands.
    const Paid paid = pay(p, spell, ges, Pay{.x = 2, .sources = idsOf(islands)});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    for (const Server_Card *island : islands) {
        EXPECT_TRUE(island->getTapped());
    }
}

TEST_F(MarchCycleTest, ExilingOneBlueCardTakesTwoOffAndUndoReturnsIt)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    Server_Card *spell = put(p, "Test March of Swirling Mist", ZoneNames::STACK);
    Server_Card *blue = drawNamed(p, QStringLiteral("Test Blue Card"));
    Server_Card *island = put(p, "Island");
    ASSERT_TRUE(spell && blue && island);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.x = 2, .sources = {island->getId()}, .picks = {blue->getId()}});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(zoneName(blue), ZoneNames::EXILE);
    EXPECT_TRUE(island->getTapped());
    EXPECT_EQ(spell->getConvoked(), 1) << "the number exiled is what the script's Exiled reads";
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_EQ(zoneName(blue), ZoneNames::HAND);
    EXPECT_FALSE(island->getTapped());
    EXPECT_EQ(spell->getConvoked(), -1);
}

TEST_F(MarchCycleTest, ExilingTwoBlueCardsStillCostsTheColouredPip)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    Server_Card *spell = put(p, "Test March of Swirling Mist", ZoneNames::STACK);
    Server_Card *blue1 = drawNamed(p, QStringLiteral("Test Blue Card"));
    Server_Card *blue2 = drawNamed(p, QStringLiteral("Test Blue Card"));
    Server_Card *island = put(p, "Island");
    ASSERT_TRUE(spell && blue1 && blue2 && island);
    GameEventStorage ges;
    const Paid paid =
        pay(p, spell, ges, Pay{.x = 2, .sources = {island->getId()}, .picks = {blue1->getId(), blue2->getId()}});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(zoneName(blue1), ZoneNames::EXILE);
    EXPECT_EQ(zoneName(blue2), ZoneNames::EXILE);
    EXPECT_TRUE(island->getTapped());
    EXPECT_EQ(spell->getConvoked(), 2);
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_EQ(zoneName(blue1), ZoneNames::HAND);
    EXPECT_EQ(zoneName(blue2), ZoneNames::HAND);
}

TEST_F(MarchCycleTest, NonBlueCardsAreNotOfferedOrAccepted)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    Server_Card *spell = put(p, "Test March of Swirling Mist", ZoneNames::STACK);
    Server_Card *blue = drawNamed(p, QStringLiteral("Test Blue Card"));
    Server_Card *red = drawNamed(p, QStringLiteral("Test Red Card"));
    Server_Card *island = put(p, "Island");
    ASSERT_TRUE(spell && blue && red && island);
    GameEventStorage ges;
    // The prompt offers only the blue card.
    const Paid asked = pay(p, spell, ges, Pay{.x = 2, .sources = {island->getId()}});
    EXPECT_FALSE(asked.response.paid());
    ASSERT_NE(game->getPendingResolve(), nullptr) << asked.response.DebugString();
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    EXPECT_EQ(game->getPendingResolve()->spec.options.first().cardId, blue->getId());
    EXPECT_EQ(game->getPendingResolve()->spec.min, 0);
    // A red card sent as a pick is refused and stays in hand.
    GameEventStorage ges2;
    const Paid bad = pay(p, spell, ges2, Pay{.x = 2, .sources = {island->getId()}, .picks = {red->getId()}});
    EXPECT_EQ(bad.code, Response::RespContextError);
    EXPECT_EQ(zoneName(red), ZoneNames::HAND);
    // Answering the question with the blue card pays with it.
    answerWith(p, {blue->getId()});
    EXPECT_EQ(zoneName(blue), ZoneNames::EXILE);
    EXPECT_EQ(zoneName(red), ZoneNames::HAND);
    EXPECT_TRUE(island->getTapped());
}

TEST_F(MarchCycleTest, OtherworldlyLightSharesThePath)
{
    startGame();
    Server_Player *p = players[0];
    emptyHand(p);
    Server_Card *spell = put(p, "Test March of Otherworldly Light", ZoneNames::STACK);
    Server_Card *blue = drawNamed(p, QStringLiteral("Test Blue Card"));
    Server_Card *island = put(p, "Island");
    ASSERT_TRUE(spell && blue && island);
    // A white spell takes white cards only: the blue card is no pick for it.
    GameEventStorage ges;
    EXPECT_EQ(pay(p, spell, ges, Pay{.x = 2, .sources = {island->getId()}, .picks = {blue->getId()}}).code,
              Response::RespContextError);
    EXPECT_EQ(zoneName(blue), ZoneNames::HAND);
}

} // namespace
