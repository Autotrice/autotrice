/** @file t8_518_acting_on_several_cards_at_once_test.cpp
 *  @brief t8-518: acting on several cards at once. A ChangeZone whose source moves too runs for the source alone
 *         with no target; a ChangeCombatants reselects each arrowed attacker, one question each; a library-to-hand
 *         mass move followed by a shuffle is planned safely. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\n"},
    // Slimefoot and Squee's shape: return this card and up to one other target creature card from the graveyard.
    {"squee", "Name:Test Squee\nManaCost:1 G\nTypes:Creature Goblin\nPT:3/3\n"
              "A:AB$ ChangeZone | Cost$ 0 | ThisDefinedAndTgts$ Self | Origin$ Graveyard | "
              "Destination$ Battlefield | ActivationZone$ Graveyard | ValidTgts$ Creature.YouOwn+Other | "
              "TargetMin$ 0 | TargetMax$ 1\n"},
    // Tuvok's shape: up to two attacking creatures each reselect their defender.
    {"signpost", "Name:Test Signpost\nManaCost:2 U\nTypes:Artifact\n"
                 "A:AB$ ChangeCombatants | Cost$ 0 | ValidTgts$ Creature.attacking | Attacking$ True | "
                 "TargetMin$ 0 | TargetMax$ 2\n"},
    // Mordenkainen's ultimate: exchange hand and library, then shuffle.
    {"exchange", "Name:Test Exchange\nManaCost:4 U\nTypes:Artifact\n"
                 "A:AB$ ChangeZoneAll | Cost$ 0 | ChangeType$ Card.YouCtrl | Origin$ Hand | "
                 "Destination$ Library | RememberChanged$ True | SubAbility$ DBMove\n"
                 "SVar:DBMove:DB$ ChangeZoneAll | ChangeType$ Card.YouCtrl+!IsRemembered | Origin$ Library | "
                 "Destination$ Hand | SubAbility$ DBShuffle\n"
                 "SVar:DBShuffle:DB$ Shuffle | Defined$ You\n"},
    // Don & Leo's shape: a TargetOnly link picks up to one artifact, then a ChangeZone moves the parent target
    // together with up to one creature target, and a last link returns what was exiled.
    {"exchanger", "Name:Test Exchanger\nManaCost:2 W\nTypes:Artifact\n"
                  "A:AB$ TargetOnly | Cost$ 0 | ValidTgts$ Artifact.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | "
                  "SubAbility$ DBExile\n"
                  "SVar:DBExile:DB$ ChangeZone | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | "
                  "ThisDefinedAndTgts$ ParentTarget | Origin$ Battlefield | Destination$ Exile | "
                  "RememberChanged$ True | SubAbility$ DBReturn\n"
                  "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ All | Destination$ Battlefield\n"},
    {"togain", "Name:Test To Gain\nManaCost:1\nTypes:Artifact\n"
               "A:AB$ TargetOnly | Cost$ 0 | ValidTgts$ Artifact.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | "
               "SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | LifeAmount$ 5\n"},
    {"selfexile", "Name:Test Self Exile\nManaCost:1\nTypes:Artifact\n"
                  "A:AB$ ChangeZone | Cost$ 0 | ThisDefinedAndTgts$ Self | Origin$ Battlefield | "
                  "Destination$ Exile | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1\n"},
    {"parentpick", "Name:Test Parent Pick\nManaCost:1\nTypes:Artifact\n"
                   "A:AB$ TargetOnly | Cost$ 0 | ValidTgts$ Artifact.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | "
                   "SubAbility$ DBExile\n"
                   "SVar:DBExile:DB$ ChangeZone | Defined$ ParentTarget | Origin$ Battlefield | "
                   "Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Squee", "Test Signpost", "Test Exchange", "Test Exchanger", "Test To Gain",
                             "Test Self Exile", "Test Parent Pick"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Ogre", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8518ActingOnSeveralCardsAtOnceTest : public ::testing::Test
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

    static Server_Card *activate(Server_Player *player, const Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(card->getZone()->getName().toStdString());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        if (player->cmdActivateAbility(cmd, rc, ges) != Response::RespOk) {
            return nullptr;
        }
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(from->getZone()->getName().toStdString());
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Server_Card *onTable(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static QString refusal(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }

    static Event_PromptRequest lastPrompt(const GameEventStorage &ges)
    {
        Event_PromptRequest request;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                const Event_PromptRequest candidate = event.GetExtension(Event_PromptRequest::ext);
                if (candidate.prompt().options_size() > 0) {
                    request = candidate;
                }
            }
        }
        return request;
    }

    /// The index of the option that names @p player as the new defender (a whole player, not a permanent).
    static int playerOption(const Event_PromptRequest &prompt, const Server_Player *player)
    {
        for (int i = 0; i < prompt.prompt().options_size(); ++i) {
            const auto &option = prompt.prompt().options(i);
            if (option.player_id() == player->getPlayerId() && option.card_id() < 0) {
                return i;
            }
        }
        return -1;
    }

    /// The index of the option with @p label, or -1.
    static int optionNamed(const Event_PromptRequest &prompt, const QString &label)
    {
        for (int i = 0; i < prompt.prompt().options_size(); ++i) {
            if (QString::fromStdString(prompt.prompt().options(i).label()) == label) {
                return i;
            }
        }
        return -1;
    }

    static Response::ResponseCode answer(Server_Player *player, const Event_PromptRequest &prompt, int option,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt.prompt().prompt_id());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static void declareAttacker(Server_Player *player, Server_Card *card, Server_Player *defender)
    {
        Command_DeclareAttacker declare;
        declare.set_card_id(card->getId());
        declare.set_defender_player_id(defender->getPlayerId());
        declare.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
    }
};

// Slimefoot and Squee: `TargetMin$ 0` on a ChangeZone whose source moves too is read now; the source alone still
// moves when no target was chosen, and a spell (whose source is on the stack) stays manual.
TEST_F(T8518ActingOnSeveralCardsAtOnceTest, SourceMoveSupportAllowsZeroTargets)
{
    const auto unsupported = [](const char *line) {
        return rules::ZoneMoveSpec::parse(rules::ScriptAbility::parse(QString::fromLatin1(line))).unsupported;
    };
    EXPECT_TRUE(unsupported("AB$ ChangeZone | Cost$ 0 | ThisDefinedAndTgts$ Self | Origin$ Graveyard | "
                            "Destination$ Battlefield | ActivationZone$ Graveyard | ValidTgts$ Creature.YouOwn+Other "
                            "| TargetMin$ 0 | TargetMax$ 1")
                    .isEmpty());
    EXPECT_TRUE(unsupported("AB$ ChangeZone | ThisDefinedAndTgts$ Self | Origin$ Graveyard | "
                            "Destination$ Battlefield | ValidTgts$ Creature | TargetMax$ X")
                    .contains(QStringLiteral("zone-param:ThisDefinedAndTgts")));
    EXPECT_TRUE(unsupported("SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | "
                            "ThisDefinedAndTgts$ Self")
                    .contains(QStringLiteral("zone-param:ThisDefinedAndTgts")));
}

TEST_F(T8518ActingOnSeveralCardsAtOnceTest, SourceReturnsAloneWithNoTarget)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *squee = put(me, "Test Squee", ZoneNames::GRAVE);
    Server_Card *token = activate(me, squee);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Squee"), 1);
    EXPECT_EQ(count(me, ZoneNames::GRAVE, "Test Squee"), 0);
    ASSERT_EQ(undoResolve(me, ges), Response::RespOk);
    EXPECT_EQ(count(me, ZoneNames::GRAVE, "Test Squee"), 1);
}

TEST_F(T8518ActingOnSeveralCardsAtOnceTest, SourceReturnsWithItsTarget)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *squee = put(me, "Test Squee", ZoneNames::GRAVE);
    Server_Card *bear = put(me, "Test Bear", ZoneNames::GRAVE);
    Server_Card *token = activate(me, squee);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Squee"), 1);
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(me, ges), Response::RespOk);
    EXPECT_EQ(count(me, ZoneNames::GRAVE, "Test Squee"), 1);
    EXPECT_EQ(count(me, ZoneNames::GRAVE, "Test Bear"), 1);
}

// CR 608.2b: a chosen target that left makes every target illegal, so nothing moves (the source stays too).
TEST_F(T8518ActingOnSeveralCardsAtOnceTest, SourceStaysWhenItsOnlyTargetLeft)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *squee = put(me, "Test Squee", ZoneNames::GRAVE);
    Server_Card *bear = put(me, "Test Bear", ZoneNames::GRAVE);
    Server_Card *token = activate(me, squee);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, bear), Response::RespOk);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage moved;
    ASSERT_EQ(me->moveCard(moved, zone(me, ZoneNames::GRAVE), {&move}, zone(me, ZoneNames::HAND), 0, 0),
              Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::GRAVE, "Test Squee"), 1);
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Squee"), 0);
    EXPECT_EQ(count(me, ZoneNames::HAND, "Test Bear"), 1);
}

// Tuvok, Chief Tactical Officer: two targets are accepted, and each attacker gets its own question.
TEST_F(T8518ActingOnSeveralCardsAtOnceTest, ChangeCombatantsReselectsEachTarget)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(
                  QStringLiteral("DB$ ChangeCombatants | ValidTgts$ Creature.attacking | Attacking$ True | "
                                 "TargetMin$ 0 | TargetMax$ 2 | Optional$ True"))),
              QStringList{});
    startGame();
    game->setActivePhase(5); // declare attackers
    Server_Player *me = players[0];
    Server_Card *first = put(me, "Test Bear");
    Server_Card *second = put(me, "Test Ogre");
    Server_Card *signpost = put(me, "Test Signpost");
    ASSERT_TRUE(first && second && signpost);
    first->setPT("2/2");
    second->setPT("3/3");
    declareAttacker(me, first, players[1]);
    declareAttacker(me, second, players[1]);
    Server_Card *token = activate(me, signpost);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, first), Response::RespOk);
    ASSERT_EQ(arrow(me, token, second), Response::RespOk);

    GameEventStorage asked;
    ASSERT_EQ(resolve(me, token, asked), Response::RespOk) << refusal(asked).toStdString();
    const Event_PromptRequest firstPrompt = lastPrompt(asked);
    const int firstOption = playerOption(firstPrompt, players[2]);
    ASSERT_GE(firstOption, 0) << "the other opponent is offered as the new defender";
    GameEventStorage firstDone;
    ASSERT_EQ(answer(me, firstPrompt, firstOption, firstDone), Response::RespOk) << refusal(firstDone).toStdString();

    // The replan asks the second attacker; the first answer is kept.
    const Event_PromptRequest secondPrompt = lastPrompt(firstDone);
    const int secondOption = playerOption(secondPrompt, players[2]);
    ASSERT_GE(secondOption, 0) << "the second attacker gets its own question";
    GameEventStorage secondDone;
    ASSERT_EQ(answer(me, secondPrompt, secondOption, secondDone), Response::RespOk);

    ASSERT_EQ(game->getCombat().getAttacks().size(), 2);
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        EXPECT_EQ(attack.defenderPlayerId, 2) << "each attacker now attacks the other opponent";
    }
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(me, undone), Response::RespOk);
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        EXPECT_EQ(attack.defenderPlayerId, 1) << "one undo takes both reselections back";
    }
}

// Mordenkainen: exchange hand and library, then shuffle. The library-to-hand move is planned against the library as
// it was, which is right because the cards it takes were already there; the final shuffle makes the order irrelevant.
TEST_F(T8518ActingOnSeveralCardsAtOnceTest, ExchangeHandAndLibraryIsSupported)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:4 U\nTypes:Sorcery\n"
                       "A:SP$ ChangeZoneAll | ChangeType$ Card.YouCtrl | Origin$ Hand | Destination$ Library | "
                       "RememberChanged$ True | SubAbility$ DBMove\n"
                       "SVar:DBMove:DB$ ChangeZoneAll | ChangeType$ Card.YouCtrl+!IsRemembered | Origin$ Library | "
                       "Destination$ Hand | SubAbility$ DBShuffle\n"
                       "SVar:DBShuffle:DB$ Shuffle | Defined$ You\n");
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
}

TEST_F(T8518ActingOnSeveralCardsAtOnceTest, ExchangeHandAndLibrarySwapsTheTwo)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *exchange = put(me, "Test Exchange");
    Server_Card *inHand = put(me, "Test Bear", ZoneNames::HAND);
    ASSERT_TRUE(exchange && inHand);
    QSet<int> libraryBefore;
    for (const Server_Card *card : zone(me, ZoneNames::DECK)->getCards()) {
        libraryBefore.insert(card->getId());
    }
    Server_Card *token = activate(me, exchange);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusal(ges).toStdString();
    QSet<int> handAfter;
    for (const Server_Card *card : zone(me, ZoneNames::HAND)->getCards()) {
        handAfter.insert(card->getId());
    }
    EXPECT_EQ(handAfter, libraryBefore) << "the old library is the new hand";
    ASSERT_EQ(zone(me, ZoneNames::DECK)->getCards().size(), 1);
    EXPECT_EQ(zone(me, ZoneNames::DECK)->getCards().first()->getId(), inHand->getId())
        << "the old hand is the new library, shuffled";
    ASSERT_EQ(undoResolve(me, ges), Response::RespOk);
    EXPECT_EQ(count(me, ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(zone(me, ZoneNames::DECK)->getCards().size(), libraryBefore.size());
}

// Don & Leo: the ChangeZone's own creature target is optional; the artifact the TargetOnly link chose moves as its
// parent target. This is the "untargeted link still runs for the parent's card" case.
TEST_F(T8518ActingOnSeveralCardsAtOnceTest, ParentTargetMovesWithoutAnOwnTarget)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *exchanger = put(me, "Test Exchanger");
    Server_Card *artifact = put(me, "Test Signpost");
    ASSERT_TRUE(exchanger && artifact);
    const int changes = artifact->getZoneChanges();
    Server_Card *token = activate(me, exchanger);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, artifact), Response::RespOk); // only the TargetOnly link's arrow
    GameEventStorage asked;
    ASSERT_EQ(resolve(me, token, asked), Response::RespOk) << refusal(asked).toStdString();
    // The arrow split between the two optional links is open, so the server asks which link takes the arrow.
    const Event_PromptRequest split = lastPrompt(asked);
    const int option = optionNamed(split, "Test Signpost");
    ASSERT_GE(option, 0);
    GameEventStorage ges;
    ASSERT_EQ(answer(me, split, option, ges), Response::RespOk);
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Signpost"), 1);
    EXPECT_EQ(count(me, ZoneNames::EXILE, "Test Signpost"), 0);
    Server_Card *back = onTable(me, "Test Signpost");
    ASSERT_NE(back, nullptr);
    EXPECT_GT(back->getZoneChanges(), changes) << "it really left and came back";
}

TEST_F(T8518ActingOnSeveralCardsAtOnceTest, ParentTargetMovesWithItsOwnTarget)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *exchanger = put(me, "Test Exchanger");
    Server_Card *artifact = put(me, "Test Signpost");
    Server_Card *bear = put(me, "Test Bear");
    ASSERT_TRUE(exchanger && artifact && bear);
    const int artifactChanges = artifact->getZoneChanges();
    const int bearChanges = bear->getZoneChanges();
    Server_Card *token = activate(me, exchanger);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, artifact), Response::RespOk);
    ASSERT_EQ(arrow(me, token, bear), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(me, token, asked), Response::RespOk) << refusal(asked).toStdString();
    const Event_PromptRequest firstSplit = lastPrompt(asked);
    const int artifactOption = optionNamed(firstSplit, "Test Signpost");
    ASSERT_GE(artifactOption, 0);
    GameEventStorage firstDone;
    ASSERT_EQ(answer(me, firstSplit, artifactOption, firstDone), Response::RespOk);
    // The last target range takes the rest of the arrows without a second question.
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Signpost"), 1);
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Bear"), 1);
    Server_Card *artifactBack = onTable(me, "Test Signpost");
    Server_Card *bearBack = onTable(me, "Test Bear");
    ASSERT_TRUE(artifactBack && bearBack);
    EXPECT_GT(artifactBack->getZoneChanges(), artifactChanges);
    EXPECT_GT(bearBack->getZoneChanges(), bearChanges);
}

// A TargetOnly link with a target still runs the links after it.
TEST_F(T8518ActingOnSeveralCardsAtOnceTest, TargetOnlyChainContinues)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *togain = put(me, "Test To Gain");
    ASSERT_NE(togain, nullptr);
    const int life = me->getLifeTotal();
    Server_Card *token = activate(me, togain);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, togain), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(me->getLifeTotal(), life + 5);
}

// A ChangeZone from the battlefield whose source moves too runs for the source alone with no target.
TEST_F(T8518ActingOnSeveralCardsAtOnceTest, SourceMovesFromBattlefieldWithoutTarget)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *self = put(me, "Test Self Exile");
    ASSERT_NE(self, nullptr);
    Server_Card *token = activate(me, self);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::EXILE, "Test Self Exile"), 1);
}

// The parent target of a link is the previous targeted link's card.
TEST_F(T8518ActingOnSeveralCardsAtOnceTest, ParentTargetIsRead)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *picker = put(me, "Test Parent Pick");
    Server_Card *artifact = put(me, "Test Signpost");
    ASSERT_TRUE(picker && artifact);
    Server_Card *token = activate(me, picker);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, artifact), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::EXILE, "Test Signpost"), 1);
}

} // namespace
