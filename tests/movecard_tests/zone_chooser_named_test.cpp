/** @file zone_chooser_named_test.cpp
 *  @brief W21-9 ZONE-CHOOSER: `DefinedPlayer$` / `Chooser$` naming one player by the permanent the ability is on
 *  (`Player.EnchantedBy`, an Aura's controller...) on an untargeted ChangeZone pick of a hand or the battlefield.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"},
    // The enchanted player picks two cards of their own hand to exile.
    {"curse", "Name:Test Curse\nManaCost:1 B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
              "A:AB$ ChangeZone | Cost$ 0 | Origin$ Hand | Destination$ Exile | DefinedPlayer$ Player.EnchantedBy | "
              "ChangeType$ Card | ChangeNum$ 2 | Mandatory$ True | Hidden$ True\n"},
    // The enchanted player picks one of their own creatures to return to its owner's hand.
    {"bounce",
     "Name:Test Bounce\nManaCost:1 B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
     "A:AB$ ChangeZone | Cost$ 0 | Origin$ Battlefield | Destination$ Hand | DefinedPlayer$ EnchantedPlayer | "
     "ChangeType$ Creature | ChangeNum$ 1 | Mandatory$ True | Hidden$ True\n"},
    // The enchanted player chooses which card leaves the Curse controller's hand.
    {"choose", "Name:Test Choose\nManaCost:1 B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
               "A:AB$ ChangeZone | Cost$ 0 | Origin$ Hand | Destination$ Exile | Chooser$ Player.EnchantedBy | "
               "ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True | Hidden$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Curse", "Test Bounce", "Test Choose"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Zombie", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneChooserNamedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    int count = 3;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame(int players_ = 3)
    {
        count = players_;
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = players_,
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
        for (int i = 0; i < players_; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < players_; ++i) {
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
        // Start from empty hands so the counts are exact.
        for (int i = 0; i < players_; ++i) {
            Server_CardZone *hand = players[i]->getZones().value(ZoneNames::HAND);
            Server_CardZone *deck = players[i]->getZones().value(ZoneNames::DECK);
            while (!hand->getCards().isEmpty()) {
                CardToMove move;
                move.set_card_id(hand->getCards().first()->getId());
                GameEventStorage ges;
                ASSERT_EQ(players[i]->moveCard(ges, hand, {&move}, deck, 0, 0), Response::RespOk);
            }
        }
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

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Puts @p script on A's battlefield enchanting B (index 1), activates its ability and resolves the token.
    Response::ResponseCode activateAndResolve(const QString &name, GameEventStorage &asked)
    {
        Server_Card *curse = put(players[0], name, ZoneNames::TABLE);
        EXPECT_NE(curse, nullptr);
        if (!curse) {
            return Response::RespInternalError;
        }
        curse->setEnchantedPlayerId(players[1]->getPlayerId());
        Command_ActivateAbility act;
        act.set_card_id(curse->getId());
        act.set_ability_index(0);
        act.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->cmdActivateAbility(act, rc, ges);
        EXPECT_EQ(code, Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        if (stack.isEmpty()) {
            return Response::RespContextError;
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(stack.last()->getId());
        return players[0]->cmdResolveCard(cmd, rc, asked);
    }

    /// True when a prompt that lists cards went to anyone but its chooser.
    static bool leaked(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) &&
                event.GetExtension(Event_PromptRequest::ext).prompt().options_size() > 0) {
                return true;
            }
        }
        return false;
    }

    static int answer(Server_Player *who, const Event_PromptRequest &request, std::initializer_list<int> options)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        for (int o : options) {
            reply.add_option(o);
        }
        ResponseContainer rc(0);
        GameEventStorage done;
        return who->cmdPromptResponse(reply, rc, done);
    }
};

} // namespace

TEST_F(ZoneChooserNamedTest, SupportCheck)
{
    auto reasons = [](const char *line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    for (const auto &script : kScripts) {
        const QString name = QString::fromLatin1(script[0]);
        if (name == QLatin1String("bear") || name == QLatin1String("zombie")) {
            continue;
        }
        const auto lookup = server.library.find(name == QLatin1String("curse")    ? QStringLiteral("Test Curse")
                                                : name == QLatin1String("bounce") ? QStringLiteral("Test Bounce")
                                                                                  : QStringLiteral("Test Choose"));
        ASSERT_TRUE(lookup);
        for (const rules::AbilitySupport &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name.toStdString() << ": " << ability.reasons.join(',').toStdString();
        }
    }
    // The trigger's defending player picks among the permanents the trigger names.
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | DefinedPlayer$ "
                      "TriggeredDefendingPlayer | Mandatory$ True | ChangeType$ Permanent | ChangeNum$ 2 | "
                      "Chooser$ DefendingPlayer | Hidden$ True"),
              QStringList{});
    EXPECT_EQ(reasons("DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Hidden$ True | ChangeType$ "
                      "Permanent.ControlledBy TriggeredTarget | ChangeNum$ 1 | Chooser$ TriggeredTarget | "
                      "Mandatory$ True"),
              QStringList{});
    // Another player picking in the same chain keeps working; an opponent of the caster's choice does not.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Chooser$ Opponent")
                    .contains(QStringLiteral("param:ChangeZone.Chooser")));
    // DefendingPlayer only means something next to a defending-player owner.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Chooser$ DefendingPlayer | "
                        "ChangeType$ Card | Hidden$ True")
                    .contains(QStringLiteral("param:ChangeZone.Chooser")));
    // Several players (every opponent) can't choose as one.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Chooser$ OppNonTriggeredTarget | "
                        "ChangeType$ Card | Hidden$ True")
                    .contains(QStringLiteral("param:ChangeZone.Chooser")));
}

TEST_F(ZoneChooserNamedTest, EnchantedPlayerPicksTwoFromTheirOwnHandAndNobodyElseSeesTheOptions)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[1], QStringLiteral("Test Zombie"), ZoneNames::HAND);
        put(players[0], QStringLiteral("Test Zombie"), ZoneNames::HAND);
        put(players[2], QStringLiteral("Test Zombie"), ZoneNames::HAND);
    }
    GameEventStorage asked;
    ASSERT_EQ(activateAndResolve(QStringLiteral("Test Curse"), asked), Response::RespOk);
    EXPECT_FALSE(leaked(asked));
    Event_PromptRequest request;
    for (const auto *item : asked.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            request = event.GetExtension(Event_PromptRequest::ext);
        }
    }
    ASSERT_EQ(request.prompt().options_size(), 3);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 3) << "nothing moves until answered";
    EXPECT_NE(answer(players[0], request, {0, 1}), Response::RespOk) << "the caster is not the chooser";
    EXPECT_NE(answer(players[2], request, {0, 1}), Response::RespOk);
    ASSERT_EQ(answer(players[1], request, {0, 1}), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 3);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), 3);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 3);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(ZoneChooserNamedTest, FewerCardsThanAskedAreTakenWithoutAPrompt)
{
    startGame();
    put(players[1], QStringLiteral("Test Zombie"), ZoneNames::HAND);
    GameEventStorage asked;
    ASSERT_EQ(activateAndResolve(QStringLiteral("Test Curse"), asked), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1);
}

TEST_F(ZoneChooserNamedTest, AnEmptyHandChangesNothing)
{
    startGame();
    GameEventStorage asked;
    ASSERT_EQ(activateAndResolve(QStringLiteral("Test Curse"), asked), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_FALSE(leaked(asked));
}

TEST_F(ZoneChooserNamedTest, TwoPlayerGameWorksTheSame)
{
    startGame(2);
    put(players[1], QStringLiteral("Test Zombie"), ZoneNames::HAND);
    put(players[1], QStringLiteral("Test Zombie"), ZoneNames::HAND);
    GameEventStorage asked;
    ASSERT_EQ(activateAndResolve(QStringLiteral("Test Curse"), asked), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 2) << "two cards, two wanted: forced";
}

TEST_F(ZoneChooserNamedTest, EnchantedPlayerPicksOnlyAmongTheirOwnPermanents)
{
    startGame();
    Server_Card *mine = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *theirs2 = put(players[1], QStringLiteral("Test Zombie"), ZoneNames::TABLE);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    ASSERT_NE(theirs2, nullptr);
    GameEventStorage asked;
    ASSERT_EQ(activateAndResolve(QStringLiteral("Test Bounce"), asked), Response::RespOk);
    Event_PromptRequest request;
    for (const auto *item : asked.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            request = event.GetExtension(Event_PromptRequest::ext);
        }
    }
    ASSERT_EQ(request.prompt().options_size(), 2) << "only the enchanted player's creatures are offered";
    EXPECT_NE(answer(players[0], request, {0}), Response::RespOk);
    ASSERT_EQ(answer(players[1], request, {0}), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(mine));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(ZoneChooserNamedTest, ChooserNamedByTheCurseTakesFromTheCastersHand)
{
    startGame();
    put(players[0], QStringLiteral("Test Zombie"), ZoneNames::HAND);
    put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    GameEventStorage asked;
    ASSERT_EQ(activateAndResolve(QStringLiteral("Test Choose"), asked), Response::RespOk);
    EXPECT_FALSE(leaked(asked));
    Event_PromptRequest request;
    for (const auto *item : asked.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            request = event.GetExtension(Event_PromptRequest::ext);
        }
    }
    ASSERT_EQ(request.prompt().options_size(), 2);
    EXPECT_NE(answer(players[0], request, {0}), Response::RespOk) << "the caster does not choose";
    ASSERT_EQ(answer(players[1], request, {0}), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 2);
}

TEST_F(ZoneChooserNamedTest, ACurseWithNobodyEnchantedChangesNothing)
{
    startGame();
    put(players[1], QStringLiteral("Test Zombie"), ZoneNames::HAND);
    Server_Card *curse = put(players[0], QStringLiteral("Test Curse"), ZoneNames::TABLE);
    ASSERT_NE(curse, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(curse->getId());
    act.set_ability_index(0);
    act.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    Command_ResolveCard cmd;
    cmd.set_card_id(zone(players[0], ZoneNames::STACK)->getCards().last()->getId());
    GameEventStorage asked;
    players[0]->cmdResolveCard(cmd, rc, asked);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}
