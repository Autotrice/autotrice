/** @file changezone_attached_to_test.cpp
 *  @brief "Return this Aura from your graveyard to the battlefield attached to that creature":
 *         `ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ ...`.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// A graveyard Aura that returns attached to the creature that entered.
const char *kAura = "Name:Test Aura\nManaCost:R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                    "TriggerZones$ Graveyard | Execute$ TrigReturn\n"
                    "SVar:TrigReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                    "AttachedTo$ TriggeredCardLKICopy | WithCountersType$ P1P1 | WithCountersAmount$ 2\n";
// The same Aura, but it can only enchant a land: a creature is not a legal host.
const char *kLandAura = "Name:Test Land Aura\nManaCost:R\nTypes:Enchantment Aura\nK:Enchant:Land\n"
                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                        "TriggerZones$ Graveyard | Execute$ TrigReturn\n"
                        "SVar:TrigReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | "
                        "Destination$ Battlefield | AttachedTo$ TriggeredCardLKICopy | WithCountersType$ P1P1\n";

// Returns itself with counters and no host.
const char *kCounterSelf = "Name:Test Ghoul\nManaCost:B\nTypes:Creature Ghoul\nPT:1/1\n"
                           "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                           "TriggerZones$ Graveyard | Execute$ TrigReturn\n"
                           "SVar:TrigReturn:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | "
                           "Destination$ Battlefield | WithCountersType$ P1P1 | WithCountersAmount$ 3\n";

// B3: when a creature enters, search the library for an Aura and put it onto the battlefield attached to this card.
const char *kSeeker = "Name:Test Seeker\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                      "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                      "TriggerZones$ Battlefield | Execute$ TrigSearch\n"
                      "SVar:TrigSearch:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | "
                      "ChangeType$ Aura.YouOwn | ChangeNum$ 1 | AttachedTo$ Self\n";
// B3: when a creature enters, put an Aura from your hand onto the battlefield attached to this card.
const char *kHandler = "Name:Test Handler\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                       "TriggerZones$ Battlefield | Execute$ TrigPut\n"
                       "SVar:TrigPut:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | "
                       "ChangeType$ Aura | ChangeNum$ 1 | AttachedTo$ Self | Hidden$ True\n";
// B3: the same hand pick, but the Aura enters tapped.
const char *kTapHandler = "Name:Test Tap Handler\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                          "TriggerZones$ Battlefield | Execute$ TrigPut\n"
                          "SVar:TrigPut:DB$ ChangeZone | Origin$ Hand | Destination$ Battlefield | "
                          "ChangeType$ Aura | ChangeNum$ 1 | AttachedTo$ Self | Hidden$ True | Tapped$ True\n";
const char *kPlainAura = "Name:Test Plain Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n";
const char *kPlainLandAura = "Name:Test Plain Land Aura\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Land\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aura", "Test Land Aura", "Test Bear", "Test Ghoul", "Test Seeker", "Test Handler",
                             "Test Tap Handler", "Test Plain Aura", "Test Plain Land Aura"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneCountersAttachedTest : public ::testing::Test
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
        server.library.addScript("aura", kAura);
        server.library.addScript("landaura", kLandAura);
        server.library.addScript("ghoul", kCounterSelf);
        server.library.addScript("seeker", kSeeker);
        server.library.addScript("handler", kHandler);
        server.library.addScript("taphandler", kTapHandler);
        server.library.addScript("plainaura", kPlainAura);
        server.library.addScript("plainlandaura", kPlainLandAura);
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves every Aura in @p player's hand except @p keep to the graveyard, so a hand pick sees one candidate.
    static void clearOtherAurasFromHand(Server_Player *player, Server_Card *keep)
    {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
        for (Server_Card *card : hand->getCards()) {
            if (card != keep && card->getName().contains(QStringLiteral("Aura"))) {
                CardToMove move;
                move.set_card_id(card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, hand, {&move}, grave, 0, 0), Response::RespOk);
            }
        }
    }

    /// Puts @p auraName in the graveyard, a Bear onto the battlefield (a command, so triggers are offered) and returns
    /// the offered trigger of the graveyard Aura. @p bear receives the Bear.
    Server_Card *enterBear(const QString &auraName, Server_Card *&bear)
    {
        if (!auraName.isEmpty()) {
            put(players[0], auraName, ZoneNames::GRAVE);
        }
        bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
        if (!bear) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        ADD_FAILURE() << "no trigger offered";
        return nullptr;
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
};

} // namespace

TEST_F(ChangezoneCountersAttachedTest, SupportCheck)
{
    auto reasons = [](const std::string &line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromStdString(line)));
    };
    const QString counters = QStringLiteral("param:ChangeZone.WithCounters");
    const QString attachedTo = QStringLiteral("param:ChangeZone.AttachedTo");
    const char *base = "DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | ";
    auto line = [&](const char *rest) { return (std::string(base) + rest); };
    EXPECT_TRUE(reasons(line("WithCountersType$ P1P1 | WithCountersAmount$ 2")).isEmpty());
    EXPECT_TRUE(reasons(line("AttachedTo$ ParentTarget | WithCountersType$ P1P1")).isEmpty());
    // Still manual: a keyword counter the server doesn't run, a missing type, another origin, another host.
    EXPECT_TRUE(reasons(line("AttachedTo$ ParentTarget | WithCountersType$ DECAYED")).contains(counters));
    EXPECT_TRUE(reasons(line("WithCountersAmount$ 2")).contains(counters));
    EXPECT_TRUE(reasons(std::string("DB$ ChangeZone | Defined$ Self | Origin$ Exile | Destination$ Battlefield | "
                                    "AttachedTo$ ParentTarget | WithCountersType$ P1P1"))
                    .contains(attachedTo));
    EXPECT_TRUE(reasons(line("AttachedTo$ Creature.YouCtrl | WithCountersType$ P1P1")).isEmpty());
    EXPECT_TRUE(reasons(line("AttachedTo$ ParentTarget | WithCountersType$ P1P1 | Tapped$ True")).contains(attachedTo));
}

TEST_F(ChangezoneCountersAttachedTest, SpecReadsBoth)
{
    const auto spec = rules::ZoneMoveSpec::parse(rules::ScriptAbility::parse(
        "DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ ParentTarget | "
        "WithCountersType$ P1P1 | WithCountersAmount$ 2"));
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_EQ(spec.attachedTo, QStringLiteral("ParentTarget"));
    EXPECT_EQ(spec.withCountersType, QStringLiteral("P1P1"));
    EXPECT_EQ(spec.withCountersAmount, 2);
}

TEST_F(ChangezoneCountersAttachedTest, ReturnsAttachedWithCounters)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QStringLiteral("Test Aura"), bear);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *aura = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QStringLiteral("Test Aura")) {
            aura = card;
        }
    }
    ASSERT_NE(aura, nullptr);
    EXPECT_EQ(aura->getParentCard(), bear);
    EXPECT_EQ(aura->getCounter(aura->counterIdForType(QStringLiteral("P1P1"))), 2);
}

TEST_F(ChangezoneCountersAttachedTest, UndoRemovesCountersAndAttachment)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QStringLiteral("Test Aura"), bear);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getCounters().isEmpty());
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}

TEST_F(ChangezoneCountersAttachedTest, SelfReturnEntersWithCounters)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QStringLiteral("Test Ghoul"), bear);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *ghoul = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QStringLiteral("Test Ghoul")) {
            ghoul = card;
        }
    }
    ASSERT_NE(ghoul, nullptr);
    EXPECT_EQ(ghoul->getCounter(ghoul->counterIdForType(QStringLiteral("P1P1"))), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(ChangezoneCountersAttachedTest, AnIllegalHostLeavesTheAuraInTheGraveyardWithoutCounters)
{
    startGame();
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QStringLiteral("Test Land Aura"), bear);
    ASSERT_NE(offer, nullptr);
    resolve(players[0], offer);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getCounters().isEmpty());
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}

namespace
{
Event_PromptRequest promptOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}
} // namespace

TEST_F(ChangezoneCountersAttachedTest, SearchPutsTheAuraOntoTheBattlefieldAttachedToTheSource)
{
    startGame();
    Server_Card *seeker = put(players[0], QStringLiteral("Test Seeker"), ZoneNames::TABLE);
    ASSERT_NE(seeker, nullptr);
    // only the Plain Aura may stay in the library to be found
    for (const char *other : {"Test Plain Land Aura", "Test Aura", "Test Land Aura"}) {
        put(players[0], QString::fromLatin1(other), ZoneNames::HAND);
    }
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QString(), bear);
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const auto code = players[0]->cmdResolveCard(resolveCmd, rc, ges);
    ASSERT_EQ(code, Response::RespOk);
    const Event_PromptRequest prompt = promptOf(ges);
    ASSERT_EQ(prompt.prompt().options_size(), 1);
    Command_PromptResponse answerCmd;
    answerCmd.set_prompt_id(prompt.prompt().prompt_id());
    answerCmd.add_option(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answerCmd, rc, done), Response::RespOk);
    Server_Card *aura = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QStringLiteral("Test Plain Aura")) {
            aura = card;
        }
    }
    ASSERT_NE(aura, nullptr);
    EXPECT_EQ(aura->getParentCard(), seeker);
}

TEST_F(ChangezoneCountersAttachedTest, SearchThatCouldFindAnAuraThatCannotAttachChangesNothing)
{
    startGame(); // the library holds an Aura that can only enchant a land, and the host is a creature
    Server_Card *seeker = put(players[0], QStringLiteral("Test Seeker"), ZoneNames::TABLE);
    ASSERT_NE(seeker, nullptr);
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QString(), bear);
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    players[0]->cmdResolveCard(resolveCmd, rc, ges);
    EXPECT_EQ(promptOf(ges).prompt().options_size(), 0);
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_FALSE(card->getName().contains(QStringLiteral("Aura")));
    }
    EXPECT_TRUE(seeker->getAttachedCards().isEmpty());
}

TEST_F(ChangezoneCountersAttachedTest, HandPickPutsTheAuraOntoTheBattlefieldAttachedToTheSource)
{
    startGame();
    Server_Card *handler = put(players[0], QStringLiteral("Test Handler"), ZoneNames::TABLE);
    ASSERT_NE(handler, nullptr);
    Server_Card *handAura = put(players[0], QStringLiteral("Test Plain Aura"), ZoneNames::HAND);
    ASSERT_NE(handAura, nullptr);
    clearOtherAurasFromHand(players[0], handAura);
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QString(), bear);
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolveCmd, rc, ges), Response::RespOk);
    const Event_PromptRequest prompt = promptOf(ges);
    if (prompt.prompt().options_size() > 0) {
        Command_PromptResponse answerCmd;
        answerCmd.set_prompt_id(prompt.prompt().prompt_id());
        answerCmd.add_option(0);
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(answerCmd, rc, done), Response::RespOk);
    }
    EXPECT_EQ(handAura->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(handAura->getParentCard(), handler);
    // one undo restores the hand and the attachment
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handAura->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_TRUE(handler->getAttachedCards().isEmpty());
}

TEST_F(ChangezoneCountersAttachedTest, HandPickThatCouldTakeAnAuraThatCannotAttachChangesNothing)
{
    startGame();
    Server_Card *handler = put(players[0], QStringLiteral("Test Handler"), ZoneNames::TABLE);
    ASSERT_NE(handler, nullptr);
    Server_Card *landAura = put(players[0], QStringLiteral("Test Plain Land Aura"), ZoneNames::HAND);
    ASSERT_NE(landAura, nullptr);
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QString(), bear);
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    players[0]->cmdResolveCard(resolveCmd, rc, ges);
    EXPECT_EQ(landAura->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_TRUE(handler->getAttachedCards().isEmpty());
}

TEST_F(ChangezoneCountersAttachedTest, HandPickAttachedEntersTapped)
{
    startGame();
    Server_Card *handler = put(players[0], QStringLiteral("Test Tap Handler"), ZoneNames::TABLE);
    ASSERT_NE(handler, nullptr);
    Server_Card *handAura = put(players[0], QStringLiteral("Test Plain Aura"), ZoneNames::HAND);
    ASSERT_NE(handAura, nullptr);
    clearOtherAurasFromHand(players[0], handAura);
    Server_Card *bear = nullptr;
    Server_Card *offer = enterBear(QString(), bear);
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const auto code = players[0]->cmdResolveCard(resolveCmd, rc, ges);
    ASSERT_EQ(code, Response::RespOk);
    const Event_PromptRequest prompt = promptOf(ges);
    if (prompt.prompt().options_size() > 0) {
        Command_PromptResponse answerCmd;
        answerCmd.set_prompt_id(prompt.prompt().prompt_id());
        answerCmd.add_option(0);
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(answerCmd, rc, done), Response::RespOk);
    }
    EXPECT_EQ(handAura->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(handAura->getParentCard(), handler);
    EXPECT_TRUE(handAura->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handAura->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_FALSE(handAura->getTapped());
}
