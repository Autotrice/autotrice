/** @file t8_755_token_add_triggers_from_test.cpp
 *  @brief `AddTriggersFrom$ ExiledCards`: the token an activated ability makes gets the triggered abilities of the
 *         cards its cost exiled. Uses the real Forge scripts from FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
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

QString forgeFile(const QString &path)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + path);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString bookText()
{
    return forgeFile(QStringLiteral("t/the_book_of_vile_darkness.txt"));
}

const char *kBook = "The Book of Vile Darkness";
const char *kEye = "Eye of Vecna";
const char *kHand = "Hand of Vecna";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {kBook, kEye, kHand, "Chatterfang, Squirrel General", "Peregrin Took", "Divine Visitation"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

class AddTriggersFromTest : public ::testing::Test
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
        if (bookText().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
        }
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("book", bookText());
        server.library.addScript("eye", forgeFile(QStringLiteral("e/eye_of_vecna.txt")));
        server.library.addScript("hand", forgeFile(QStringLiteral("h/hand_of_vecna.txt")));
        server.library.addScript("chatterfang", forgeFile(QStringLiteral("c/chatterfang_squirrel_general.txt")));
        server.library.addScript("peregrin", forgeFile(QStringLiteral("p/peregrin_took.txt")));
        server.library.addScript("visitation", forgeFile(QStringLiteral("d/divine_visitation.txt")));
        server.library.addTokenScript("g_1_1_squirrel",
                                      forgeFile(QStringLiteral("../tokenscripts/g_1_1_squirrel.txt")));
        server.library.addTokenScript("c_a_food_sac", forgeFile(QStringLiteral("../tokenscripts/c_a_food_sac.txt")));
        server.library.addTokenScript("w_4_4_angel_flying_vigilance",
                                      forgeFile(QStringLiteral("../tokenscripts/w_4_4_angel_flying_vigilance.txt")));
        server.library.addTokenScript("vecna", forgeFile(QStringLiteral("../tokenscripts/vecna.txt")));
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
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

    static QList<Server_Card *> named(Server_Player *player, const char *zoneName, const QString &name)
    {
        QList<Server_Card *> found;
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                found.append(card);
            }
        }
        return found;
    }

    /// Activates the Book's ability, asking the server to pay its cost; returns the ability token.
    Server_Card *activate(Server_Card *book, bool payCost = true)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(book->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    Response::ResponseCode resolve(Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdResolveCard(cmd, rc, ges);
        game->offerTriggers(ges); // as the command handler does at the end of a command
        return code;
    }

    /// Entry triggers and the like left on the stack by the setup.
    void clearStack()
    {
        for (const Server_Card *card : QList<Server_Card *>(zone(players[0], ZoneNames::STACK)->getCards())) {
            CardToMove what;
            what.set_card_id(card->getId());
            GameEventStorage ges;
            players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&what}, zone(players[0], ZoneNames::GRAVE),
                                 0, 0);
        }
    }

    /// The triggers offered when the turn reaches @p phase.
    int offeredAt(int phase)
    {
        const int before = zone(players[0], ZoneNames::STACK)->getCards().size();
        game->setActivePhase(phase);
        const int made = zone(players[0], ZoneNames::STACK)->getCards().size() - before;
        clearStack();
        return made;
    }

    bool allOnTable()
    {
        return named(players[0], ZoneNames::TABLE, kBook).size() == 1 &&
               named(players[0], ZoneNames::TABLE, kEye).size() == 1 &&
               named(players[0], ZoneNames::TABLE, kHand).size() == 1;
    }
};

TEST_F(AddTriggersFromTest, RealBookIsSupported)
{
    EXPECT_EQ(reasonsOf(bookText()), QStringList());
}

TEST_F(AddTriggersFromTest, OtherFormsStayRefused)
{
    const QString refused = QStringLiteral("token-param:Token.AddTriggersFrom");
    const QString head = QStringLiteral("Name:Test\nTypes:Artifact\n");
    const QString tail = QStringLiteral(" | TokenScript$ vecna | AddTriggersFrom$ ");
    for (const QString &line :
         {QStringLiteral("A:AB$ Token | Cost$ T") + tail + "ExiledCards\n",
          QStringLiteral("A:AB$ Token | Cost$ T Exile<1/CARDNAME>") + tail + "Remembered\n",
          QStringLiteral("A:AB$ Token | Cost$ T Exile<2/Artifact.YouCtrl>") + tail + "ExiledCards\n",
          QStringLiteral("A:SP$ Token | Cost$ 1") + tail + "ExiledCards\n"}) {
        EXPECT_TRUE(reasonsOf(head + line).contains(refused)) << line.toStdString();
    }
}

TEST_F(AddTriggersFromTest, TokenGainsTheExiledCardsTriggersAndBothStepsUndo)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *book = put(p, kBook);
    ASSERT_NE(put(p, kEye), nullptr);
    ASSERT_NE(put(p, kHand), nullptr);
    clearStack();

    ASSERT_NE(activate(book), nullptr);
    EXPECT_TRUE(named(p, ZoneNames::TABLE, kBook).isEmpty());
    EXPECT_EQ(named(p, ZoneNames::EXILE, kBook).size(), 1);
    EXPECT_EQ(named(p, ZoneNames::EXILE, kEye).size(), 1);
    EXPECT_EQ(named(p, ZoneNames::EXILE, kHand).size(), 1);

    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage undone;
    ASSERT_EQ(p->cmdUndoMana(undo, rc, undone), Response::RespOk);
    EXPECT_TRUE(allOnTable()) << "the whole cost undoes as one step";
    ASSERT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1) << "the unpaid ability stays";
    EXPECT_TRUE(zone(p, ZoneNames::STACK)->getCards().first()->getPaidExiledObjects().isEmpty());

    clearStack();
    Server_Card *ability = activate(named(p, ZoneNames::TABLE, kBook).first());
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(ability, ges), Response::RespOk);
    ASSERT_EQ(named(p, ZoneNames::TABLE, "Vecna").size(), 1);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1) << "Vecna enters with the Eye's enters trigger";
    clearStack();

    const rules::CardScriptLibrary &library = *game->getRoom()->getServer()->getCardScriptLibrary();
    const Server_Card *vecna = named(p, ZoneNames::TABLE, "Vecna").first();
    for (const bool cached : {true, false}) {
        serverrules::setEvalCacheEnabledForTest(cached);
        serverrules::BoardEvalScope scope(game, library);
        EXPECT_EQ(grantedTriggersOf(game, library, vecna).lines.size(), 4)
            << "the Eye's two, the Hand's and the Book's own; cached " << cached;
    }
    serverrules::setEvalCacheEnabledForTest(true);

    EXPECT_EQ(offeredAt(1), 1) << "Eye of Vecna's upkeep trigger";
    EXPECT_EQ(offeredAt(4), 1) << "Hand of Vecna's combat trigger";

    Command_UndoResolve undoResolve;
    GameEventStorage back;
    ASSERT_EQ(p->cmdUndoResolve(undoResolve, rc, back), Response::RespOk);
    EXPECT_TRUE(named(p, ZoneNames::TABLE, "Vecna").isEmpty());
    EXPECT_EQ(offeredAt(1), 0);
}

TEST_F(AddTriggersFromTest, MissingCostCardPaysNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *book = put(p, kBook);
    ASSERT_NE(put(p, kEye), nullptr);
    clearStack();

    Command_ActivateAbility cmd;
    cmd.set_card_id(book->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    p->cmdActivateAbility(cmd, rc, ges);
    EXPECT_EQ(named(p, ZoneNames::TABLE, kBook).size(), 1);
    EXPECT_EQ(named(p, ZoneNames::TABLE, kEye).size(), 1);
    EXPECT_TRUE(named(p, ZoneNames::EXILE, kEye).isEmpty());
}

TEST_F(AddTriggersFromTest, CostPaidByHandIsNotResolvedWithoutTheTriggers)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *book = put(p, kBook);
    ASSERT_NE(put(p, kEye), nullptr);
    ASSERT_NE(put(p, kHand), nullptr);
    clearStack();

    Server_Card *ability = activate(book, false);
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    resolve(ability, ges);
    EXPECT_TRUE(named(p, ZoneNames::TABLE, "Vecna").isEmpty());
}

/// Only the token the Book's ability makes may carry the gained triggers (CR 111.3, 614.16): a token another effect
/// adds or swaps in is not "the token" the ability creates.
class AddTriggersFromReplacementTest : public AddTriggersFromTest
{
protected:
    void expectOnlyVecnaGainsTriggers(const char *replacer)
    {
        startGame();
        Server_Player *p = players[0];
        Server_Card *book = put(p, kBook);
        ASSERT_NE(put(p, kEye), nullptr);
        ASSERT_NE(put(p, kHand), nullptr);
        ASSERT_NE(put(p, replacer), nullptr);
        clearStack();
        Server_Card *ability = activate(book);
        ASSERT_NE(ability, nullptr);
        GameEventStorage ges;
        resolve(ability, ges);
        for (const Server_Card *card : zone(p, ZoneNames::TABLE)->getCards()) {
            if (card->getName() != QLatin1String("Vecna")) {
                EXPECT_TRUE(card->getGainedTriggers().isEmpty()) << card->getName().toStdString();
            }
        }
    }
};

TEST_F(AddTriggersFromReplacementTest, TokenAdderDoesNotGiveTheTriggersToTheAddedToken)
{
    expectOnlyVecnaGainsTriggers("Chatterfang, Squirrel General");
}

TEST_F(AddTriggersFromReplacementTest, FoodAdderDoesNotGiveTheTriggersToTheFood)
{
    expectOnlyVecnaGainsTriggers("Peregrin Took");
}

TEST_F(AddTriggersFromReplacementTest, ReplacedTokensDoNotGetTheTriggers)
{
    expectOnlyVecnaGainsTriggers("Divine Visitation");
}

TEST_F(AddTriggersFromTest, ExiledCardThatLeftExileGrantsNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *book = put(p, kBook);
    ASSERT_NE(put(p, kEye), nullptr);
    ASSERT_NE(put(p, kHand), nullptr);
    clearStack();
    Server_Card *ability = activate(book);
    ASSERT_NE(ability, nullptr);
    // The Eye leaves exile before the ability resolves: it is a new object, no longer one of the exiled cards.
    Server_Card *eye = named(p, ZoneNames::EXILE, kEye).first();
    CardToMove move;
    move.set_card_id(eye->getId());
    GameEventStorage moved;
    ASSERT_EQ(p->moveCard(moved, zone(p, ZoneNames::EXILE), {&move}, zone(p, ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(ability, ges), Response::RespOk);
    ASSERT_EQ(named(p, ZoneNames::TABLE, "Vecna").size(), 1);
    clearStack();
    const Server_Card *vecna = named(p, ZoneNames::TABLE, "Vecna").first();
    ASSERT_NE(vecna, nullptr);
    for (const auto &[name, svar] : vecna->getGainedTriggers()) {
        EXPECT_NE(name, QString(kEye)) << svar.toStdString();
    }
    EXPECT_EQ(offeredAt(1), 0) << "the Eye's upkeep trigger is not gained";
    EXPECT_EQ(offeredAt(4), 1) << "the Hand, still exiled, is";
}

} // namespace
