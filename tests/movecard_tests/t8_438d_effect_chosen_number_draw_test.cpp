/** @file t8_438d_effect_chosen_number_draw_test.cpp
 *  @brief t8-438d: an Effect that stamps `SetChosenNumber$` and holds a Draw replacement whose Dig reads it as
 *         `Count$ChosenNumber` (Aladdin's Lamp: look at the top X, keep one, the rest on the bottom, then draw). The
 *         gate runs the chain, retires the Effect once, and undo restores all of it. Real Forge script for the
 *         support check (skipped without FORGE_CARDSFOLDER); made-up scripts for the game.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QString forgeScript(const QString &name)
{
    const QString dir = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (dir.isEmpty()) {
        return {};
    }
    QFile file(dir + QLatin1Char('/') + name.at(0) + QLatin1Char('/') + name + QStringLiteral(".txt"));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"squall", "Name:Test Squall\nManaCost:2 R W\nTypes:Legendary Creature Human Knight\nPT:3/3\n"
               "K:ETBReplacement:Other:ChooseNumber\n"
               "SVar:ChooseNumber:DB$ ChooseNumber | Defined$ You\n"
               "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent | "
               "ValidAttackers$ Creature.powerEQChosen,Creature.toughnessEQChosen | "
               "TriggerZones$ Battlefield | Execute$ TrigDealDamage\n"
               "SVar:TrigDealDamage:DB$ DealDamage | Defined$ TriggeredAttackedTarget | NumDmg$ X | "
               "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n"
               "SVar:X:Count$CardPower\n"
               "SVar:Y:Count$Valid Creature.TriggeredAttackers+powerEQChosen,"
               "Creature.TriggeredAttackers+toughnessEQChosen\n"},
    {"squall2", "Name:Test Squall Two\nManaCost:2 R W\nTypes:Legendary Creature Human Knight\nPT:3/3\n"
                "K:ETBReplacement:Other:ChooseNumber\n"
                "SVar:ChooseNumber:DB$ ChooseNumber | Defined$ You\n"
                "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent | "
                "ValidAttackers$ Creature.powerEQChosen,Creature.toughnessEQChosen | "
                "TriggerZones$ Battlefield | Execute$ TrigDealDamage\n"
                "SVar:TrigDealDamage:DB$ DealDamage | Defined$ TriggeredAttackedTarget | NumDmg$ X\n"
                "SVar:X:Count$CardPower\n"},
    {"squall3", "Name:Test Squall Three\nManaCost:2 R W\nTypes:Legendary Creature Human Knight\nPT:3/3\n"
                "K:ETBReplacement:Other:ChooseNumber\n"
                "SVar:ChooseNumber:DB$ ChooseNumber | Defined$ You\n"
                "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent | "
                "ValidAttackers$ Creature.powerEQChosen,Creature.toughnessEQChosen | "
                "TriggerZones$ Battlefield | Execute$ TrigDealDamage\n"
                "SVar:TrigDealDamage:DB$ DealDamage | Defined$ TriggeredAttackedTarget | NumDmg$ X | "
                "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n"
                "SVar:X:Count$CardPower\n"
                "SVar:Y:Count$Valid Creature.TriggeredAttackers\n"},
    {"squall4", "Name:Test Squall Four\nManaCost:2 R W\nTypes:Legendary Creature Human Knight\nPT:3/3\n"
                "K:ETBReplacement:Other:ChooseNumber\n"
                "SVar:ChooseNumber:DB$ ChooseNumber | Defined$ You\n"
                "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent | "
                "ValidAttackers$ Creature.powerEQChosen,Creature.toughnessEQChosen | "
                "TriggerZones$ Battlefield | Execute$ TrigDealDamage\n"
                "SVar:TrigDealDamage:DB$ DealDamage | Defined$ TriggeredAttackedTarget | NumDmg$ X | "
                "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n"
                "SVar:X:Count$CardPower\n"
                "SVar:Y:Count$Valid Creature.powerEQChosen,Creature.toughnessEQChosen\n"},
    {"a23", "Name:Test Two Three\nManaCost:1 G\nTypes:Creature Bear\nPT:2/3\n"},
    {"a32", "Name:Test Three Two\nManaCost:1 G\nTypes:Creature Bear\nPT:3/2\n"},
    {"a44", "Name:Test Four Four\nManaCost:3 G\nTypes:Creature Bear\nPT:4/4\n"},
    {"a22", "Name:Test Two Two\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1\n"},
    {"divination", "Name:Test Divination\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 2\n"},
    // Aladdin's Lamp, made up under another name and with a fixed number.
    {"lamp", "Name:Test Lamp\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ Effect | SetChosenNumber$ 3 | ReplacementEffects$ DrawReplace\n"
             "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ LampDraw | Description$ x\n"
             "SVar:LampDraw:DB$ Dig | DigNum$ Count$ChosenNumber | ChangeNum$ 1 | RestRandomOrder$ True | "
             "DestinationZone$ Library | LibraryPosition$ 0 | SubAbility$ DBDraw\n"
             "SVar:DBDraw:DB$ Draw | SubAbility$ ExileEffect\n"
             "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
};

const char *kTokenScripts[][2] = {
    {"g_2_2_bear", "Name:Bear\nManaCost:no cost\nColors:green\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Lamp", "Test Cantrip", "Test Divination", "Test Squall", "Test Squall Two", "Test Squall Three", "Test Squall Four", "Test Two Three",
                             "Test Four Four", "Test Two Two", "Test Three Two"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LampDrawTest : public ::testing::Test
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
        for (const auto &[path, text] : kTokenScripts) {
            server.library.addTokenScript(path, text);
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

    void startGame(bool automate = true)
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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

    /// The Effect held by @p player that carries replacement lines.
    int heldDrawReplacements(Server_Player *player) const
    {
        int held = 0;
        for (const auto &effect : game->getEffectStatics()) {
            if (effect.controllerId == player->getPlayerId() && !effect.replacements.isEmpty()) {
                ++held;
            }
        }
        return held;
    }

    static Event_PromptRequest promptOf(const GameEventStorage &ges)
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

    static Response::ResponseCode answer(Server_Player *player, const Event_PromptRequest &request, unsigned option)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(request.prompt().prompt_id());
        cmd.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// The gap records written so far, as `code: detail`, for a failing expectation.
    QStringList gaps() const
    {
        QStringList out;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            out << gap.code + QStringLiteral(": ") + gap.detail;
        }
        return out;
    }
};

TEST_F(LampDrawTest, LooksAtTheChosenNumberKeepsOneAndDrawsItThenRetires)
{
    startGame();
    Server_Card *lamp = put(players[0], "Test Lamp", ZoneNames::STACK);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    const QList<Server_Card *> deck = zone(players[0], ZoneNames::DECK)->getCards();
    QSet<int> topThree;
    for (int i = 0; i < 3; ++i) {
        topThree.insert(deck[i]->getId());
    }

    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], lamp, cast), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    ASSERT_EQ(heldDrawReplacements(players[0]), 1);

    GameEventStorage draw;
    ASSERT_EQ(resolve(players[0], cantrip, draw), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    const Event_PromptRequest pick = promptOf(draw); // which of the three looked at stays on top
    ASSERT_TRUE(pick.has_prompt()) << "the Dig asks which card to keep";
    ASSERT_EQ(answer(players[0], pick, 0), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 1);
    EXPECT_EQ(heldDrawReplacements(players[0]), 0) << "the once-only Effect is used up";
    // The drawn card is one of the three looked at; the other two are the bottom two cards of the library.
    int drawnId = -1;
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (topThree.contains(card->getId())) {
            drawnId = card->getId();
        }
    }
    ASSERT_NE(drawnId, -1);
    const QList<Server_Card *> after = zone(players[0], ZoneNames::DECK)->getCards();
    QSet<int> bottomTwo{after[after.size() - 1]->getId(), after[after.size() - 2]->getId()};
    QSet<int> rest = topThree;
    rest.remove(drawnId);
    EXPECT_EQ(bottomTwo, rest);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(heldDrawReplacements(players[0]), 1) << "undo puts the Effect back";
    const QList<Server_Card *> restored = zone(players[0], ZoneNames::DECK)->getCards();
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(restored[i]->getId(), deck[i]->getId()) << "undo puts the library back in order";
    }
}

} // namespace

TEST(T8438dEffectChosenNumberDraw, AladdinsLampIsRead)
{
    const QString text = forgeScript(QStringLiteral("aladdins_lamp"));
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList problems = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (!ability.supported) {
            problems.append(ability.source + QLatin1Char(' ') + ability.api + QLatin1Char(':') +
                            ability.reasons.join(QLatin1Char('|')));
        }
    }
    EXPECT_TRUE(problems.isEmpty()) << problems.join(QStringLiteral(" ; ")).toStdString();
}

namespace
{
const char *kSquall = "Name:Test Squall\nManaCost:2 R W\nTypes:Legendary Creature Human Knight\nPT:3/3\n"
                      "K:ETBReplacement:Other:ChooseNumber\n"
                      "SVar:ChooseNumber:DB$ ChooseNumber | Defined$ You\n"
                      "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Opponent | "
                      "ValidAttackers$ Creature.powerEQChosen,Creature.toughnessEQChosen | "
                      "TriggerZones$ Battlefield | Execute$ TrigDealDamage\n"
                      "SVar:TrigDealDamage:DB$ DealDamage | Defined$ TriggeredAttackedTarget | NumDmg$ X | "
                      "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n"
                      "SVar:X:Count$CardPower\n"
                      "SVar:Y:Count$Valid Creature.TriggeredAttackers+powerEQChosen,"
                      "Creature.TriggeredAttackers+toughnessEQChosen\n";
} // namespace

TEST(T8972SquallChosenAttackers, ScriptIsFullySupported)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kSquall)).faces[0]);
    QStringList problems = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (!ability.supported) {
            problems.append(ability.source + QLatin1Char(' ') + ability.api + QLatin1Char(':') +
                            ability.reasons.join(QLatin1Char('|')));
        }
    }
    EXPECT_TRUE(problems.isEmpty()) << problems.join(QStringLiteral(" ; ")).toStdString();
}

namespace
{
class SquallTest : public LampDrawTest
{
protected:
    Response::ResponseCode send(Server_Player *player, GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Squall enters under player 0's control and its controller chooses @p number.
    Server_Card *enterSquall(int number, const char *name = "Test Squall")
    {
        Server_Card *card = put(players[0], name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(players[0], command), Response::RespOk);
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return nullptr;
        }
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_amount(number);
        GameCommand answerCommand;
        answerCommand.MutableExtension(Command_PromptResponse::ext)->CopyFrom(response);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        EXPECT_EQ(send(responder, answerCommand), Response::RespOk);
        return zone(players[0], ZoneNames::TABLE)->getCard(card->getId());
    }

    Response::ResponseCode declare(Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode confirm()
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    QList<Server_Card *> offers() const
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Attackers by name: each goes to the player index given; returns the offered Squall triggers.
    QList<Server_Card *> attack(const QList<QPair<QString, int>> &attackers)
    {
        game->setActivePhase(5); // declare attackers
        for (const auto &[name, defender] : attackers) {
            Server_Card *creature = put(players[0], name);
            EXPECT_EQ(declare(creature, players[defender]->getPlayerId()), Response::RespOk);
        }
        EXPECT_EQ(confirm(), Response::RespOk);
        return offers();
    }
};

TEST_F(SquallTest, MatchingAttackerDealsSquallsPowerOnce)
{
    startGame();
    ASSERT_NE(enterSquall(3), nullptr);
    const int before = life(players[1]);
    const QList<Server_Card *> offered = attack({{"Test Two Three", 1}, {"Test Four Four", 1}});
    ASSERT_EQ(offered.size(), 1) << gaps().join(QLatin1Char('\n')).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offered.first(), ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), before - 3) << gaps().join(QLatin1Char('\n')).toStdString()
                                            << " pending=" << (game->getPendingResolve() != nullptr)
                                            << " offers=" << offers().size();
}

TEST_F(SquallTest, DbgA)
{
    startGame();
    ASSERT_NE(enterSquall(3), nullptr);
    const int before = life(players[1]);
    const auto o = attack({{"Test Two Three", 1}});
    ASSERT_EQ(o.size(), 1);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], o.first(), ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), before - 3) << "A " << gaps().join(QLatin1Char('\n')).toStdString() << " stack="
                                             << zone(players[0], ZoneNames::STACK)->getCards().size()
                                             << " p2=" << life(players[2]);
}

TEST_F(SquallTest, DbgA2)
{
    startGame();
    ASSERT_NE(enterSquall(3, "Test Squall Two"), nullptr);
    const int before = life(players[1]);
    const auto o = attack({{"Test Two Three", 1}});
    ASSERT_EQ(o.size(), 1);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], o.first(), ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), before - 3) << "A2 " << gaps().join(QLatin1Char('\n')).toStdString();
}

TEST_F(SquallTest, DbgA3)
{
    startGame();
    ASSERT_NE(enterSquall(3, "Test Squall Three"), nullptr);
    const int before = life(players[1]);
    const auto o = attack({{"Test Two Three", 1}});
    ASSERT_EQ(o.size(), 1);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], o.first(), ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), before - 3) << "A3";
}

TEST_F(SquallTest, DbgA4)
{
    startGame();
    ASSERT_NE(enterSquall(3, "Test Squall Four"), nullptr);
    const int before = life(players[1]);
    const auto o = attack({{"Test Two Three", 1}});
    ASSERT_EQ(o.size(), 1);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], o.first(), ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), before - 3) << "A4";
}

TEST_F(SquallTest, DbgB)
{
    startGame();
    ASSERT_NE(enterSquall(3), nullptr);
    const auto o = attack({{"Test Two Three", 1}, {"Test Three Two", 2}});
    QStringList names;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        names << c->getName() + QString::number(c->getOfferedEvent().eventTargetPlayers.value(0, -9));
    }
    EXPECT_EQ(o.size(), 2) << "B " << names.join(',').toStdString();
}

TEST_F(SquallTest, DbgC)
{
    startGame();
    ASSERT_NE(enterSquall(3), nullptr);
    EXPECT_EQ(attack({{"Test Three Two", 2}, {"Test Four Four", 2}}).size(), 1) << "C";
}

TEST_F(SquallTest, NoMatchingAttackerOffersNothing)
{
    startGame();
    ASSERT_NE(enterSquall(3), nullptr);
    EXPECT_EQ(attack({{"Test Two Two", 1}, {"Test Four Four", 1}}).size(), 0);
}

TEST_F(SquallTest, EachAttackedOpponentWithAMatchingAttackerGetsItsOwnTrigger)
{
    startGame();
    ASSERT_NE(enterSquall(3), nullptr);
    const int before1 = life(players[1]);
    const int before2 = life(players[2]);
    const QList<Server_Card *> offered = attack({{"Test Two Three", 1}, {"Test Three Two", 2}, {"Test Four Four", 2}});
    ASSERT_EQ(offered.size(), 2) << gaps().join(QLatin1Char('\n')).toStdString();
    for (Server_Card *offer : offered) {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    }
    EXPECT_EQ(life(players[1]), before1 - 3);
    EXPECT_EQ(life(players[2]), before2 - 3);
}
} // namespace
