/** @file train_t8_361_acting_player_reader_validtgts_p2_test.cpp
 *  @brief ValidTgts on NameCard (the targeted player names the card) and FlipCoin (a combat-relation target), plus
 *         the Play form of Memory Vampire. Scripts are the Forge lines of the cards named in each test.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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

QStringList faceReasons(const QString &lines, const QString &types = QStringLiteral("Creature Test"))
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:") +
                                                              types + QStringLiteral("\nPT:1/1\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool raises(const QStringList &reasons, const QString &tag)
{
    for (const QString &reason : reasons) {
        if (reason.contains(tag)) {
            return true;
        }
    }
    return false;
}

const QString kPetra =
    "A:AB$ NameCard | Cost$ T | ValidTgts$ Player | SubAbility$ DBDig | AILogic$ MostProminentInComputerDeck\n"
    "SVar:DBDig:DB$ Dig | DigNum$ 1 | Defined$ Targeted | ChangeNum$ All | ChangeValid$ Card.NamedCard | "
    "DestinationZone2$ Graveyard | Reveal$ True | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearNamedCard$ True\n";

const QString kPlasma =
    "A:AB$ FlipCoin | Cost$ PayEnergy<2> | ValidTgts$ Creature.blockingEquipped | WinSubAbility$ ExileIt | "
    "LoseSubAbility$ DamageIt | TgtPrompt$ Select target creature blocking equipped creature\n"
    "SVar:ExileIt:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ Targeted\n"
    "SVar:DamageIt:DB$ DealDamage | NumDmg$ 1 | Defined$ Targeted\n";

const QString kVampire =
    "K:Flying\n"
    "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigMill | "
    "TriggerZones$ Battlefield\n"
    "SVar:TrigMill:DB$ Mill | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ MaxTgt | NumCards$ X | SubAbility$ "
    "TrigImmediateTrig\n"
    "SVar:TrigImmediateTrig:DB$ ImmediateTrigger | UnlessCost$ CollectEvidence<9> | UnlessPayer$ You | "
    "UnlessSwitched$ True | Execute$ TrigCast\n"
    "SVar:TrigCast:DB$ Play | ValidTgts$ Card.nonLand+OwnedBy Spawner>TriggeredDefendingPlayer | TgtZone$ Graveyard | "
    "ValidSA$ Spell | WithoutManaCost$ True | Optional$ True\n"
    "SVar:MaxTgt:PlayerCountPlayers$Amount\nSVar:X:TriggerCount$DamageAmount\n";

} // namespace

TEST(T8361ValidTgtsP2, NameCardTargetPlayerIsTheNamer)
{
    EXPECT_FALSE(raises(faceReasons(kPetra), "NameCard.ValidTgts")) << faceReasons(kPetra).join(";").toStdString();
    EXPECT_FALSE(raises(faceReasons(kPetra), "choose:")) << faceReasons(kPetra).join(";").toStdString();
}

TEST(T8361ValidTgtsP2, NameCardRefusesFormsTheServerCannotAsk)
{
    // a card target, or a target together with another chooser, stays manual
    EXPECT_TRUE(raises(faceReasons("A:AB$ NameCard | Cost$ T | ValidTgts$ Creature\n"), "choose:name-validtgts"));
    EXPECT_TRUE(raises(faceReasons("A:AB$ NameCard | Cost$ T | ValidTgts$ Player | Defined$ Opponent\n"), "choose"));
    EXPECT_TRUE(
        raises(faceReasons("A:AB$ NameCard | Cost$ T | ValidTgts$ Player | TargetMax$ 2\n"), "choose:name-validtgts"));
}

TEST(T8361ValidTgtsP2, FlipCoinReadsACombatRelationTarget)
{
    const QStringList reasons = faceReasons(kPlasma, QStringLiteral("Artifact Equipment"));
    EXPECT_FALSE(raises(reasons, "FlipCoin.ValidTgts")) << reasons.join(";").toStdString();
}

TEST(T8361ValidTgtsP2, PlayReadsASpawnerPlayerSelector)
{
    const QStringList reasons = faceReasons(kVampire);
    EXPECT_FALSE(raises(reasons, "Play.ValidTgts")) << reasons.join(";").toStdString();
}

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
    {"namer", "Name:Test Namer\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ NameCard | Cost$ 0 | ValidTgts$ Player | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"sphinx", "Name:Test Sphinx\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ NameCard | Cost$ 0 | ValidTgts$ Player | SubAbility$ DBClear\n"
               "SVar:DBClear:DB$ Cleanup | ClearNamedCard$ True\n"},
    {"arcanix", "Name:Test Arcanix\nManaCost:4\nTypes:Artifact\n"
                "A:AB$ NameCard | Cost$ 0 | ValidTgts$ Player | SubAbility$ DBDig\n"
                "SVar:DBDig:DB$ Dig | DigNum$ 1 | Defined$ Targeted | ChangeNum$ All | ChangeValid$ Card.NamedCard | "
                "DestinationZone2$ Graveyard | Reveal$ True | RememberChanged$ True | SubAbility$ DBDamage\n"
                "SVar:DBDamage:DB$ DealDamage | NumDmg$ 2 | Defined$ Targeted | ConditionDefined$ Remembered | "
                "ConditionPresent$ Card.NamedCard | ConditionCompare$ EQ0 | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearNamedCard$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 24 ? "Test Bear" : (i < 26 ? "Test Namer" : (i < 28 ? "Test Sphinx" : "Test Arcanix")),
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8361ServerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    /// Activates ability 0 of @p source and returns the token on the stack.
    Server_Card *activate(Server_Card *source)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    /// An arrow from @p token to a card (@p card) or a player (@p player).
    void aim(Server_Card *token, Server_Card *card, Server_Player *player = nullptr)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(token->getId());
        arrow.set_target_player_id(card ? players[0]->getPlayerId() : player->getPlayerId());
        if (card) {
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(card->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    Response::ResponseCode resolve(Server_Card *token)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    static QList<int> rememberedIds(const EffectStatic &entry)
    {
        QList<int> ids;
        for (const RememberedObject &object : entry.remembered) {
            ids.append(object.cardId);
        }
        std::sort(ids.begin(), ids.end());
        return ids;
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answerText(const std::string &text, int who)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.set_text(text);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[who]->cmdPromptResponse(cmd, rc, ges);
    }
};

// Petra Sphinx / Vexing Arcanix: the targeted player, not the caster, is asked for the name.
TEST_F(T8361ServerTest, TheTargetedPlayerNamesTheCard)
{
    startGame();
    Server_Card *namer = put(players[0], "Test Namer");
    ASSERT_NE(namer, nullptr);
    Server_Card *token = activate(namer);
    ASSERT_NE(token, nullptr);
    aim(token, nullptr, players[1]);
    ASSERT_EQ(resolve(token), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    EXPECT_TRUE(namer->getChosenName().isEmpty());
    EXPECT_NE(answerText("Test Bear", 0), Response::RespOk); // the caster may not answer for them
    EXPECT_TRUE(namer->getChosenName().isEmpty());
    ASSERT_EQ(answerText("Test Bear", 1), Response::RespOk);
    EXPECT_EQ(namer->getChosenName(), QStringLiteral("Test Bear"));

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_TRUE(namer->getChosenName().isEmpty());
}

// Cleanup | ClearNamedCard$ True: the name and its "Chosen:" line are gone once the resolve ends, also on a
// re-activation.
TEST_F(T8361ServerTest, ClearNamedCardForgetsTheNameAndItsAnnotation)
{
    startGame();
    Server_Card *sphinx = put(players[0], "Test Sphinx");
    ASSERT_NE(sphinx, nullptr);
    for (int round = 0; round < 2; ++round) {
        Server_Card *token = activate(sphinx);
        ASSERT_NE(token, nullptr);
        aim(token, nullptr, players[1]);
        ASSERT_EQ(resolve(token), Response::RespOk);
        ASSERT_NE(pendingId(), 0u);
        ASSERT_EQ(answerText("Test Bear", 1), Response::RespOk);
        EXPECT_TRUE(sphinx->getChosenName().isEmpty());
        EXPECT_FALSE(sphinx->getAnnotation().contains(QStringLiteral("Chosen:")))
            << sphinx->getAnnotation().toStdString();
    }
}

// Vexing Arcanix: the 2 damage is dealt only when the revealed card is not the one named.
TEST_F(T8361ServerTest, ArcanixDamagesOnlyWhenTheNameMissed)
{
    startGame();
    Server_Card *arcanix = put(players[0], "Test Arcanix");
    ASSERT_NE(arcanix, nullptr);
    for (const bool hit : {true, false}) {
        const QList<Server_Card *> library = zone(players[1], ZoneNames::DECK)->getCards();
        ASSERT_FALSE(library.isEmpty());
        const QString top = library.first()->getName();
        const QString named =
            hit ? top
                : (top == QStringLiteral("Test Bear") ? QStringLiteral("Test Namer") : QStringLiteral("Test Bear"));
        const int before = players[1]->getLifeTotal();
        Server_Card *token = activate(arcanix);
        ASSERT_NE(token, nullptr);
        aim(token, nullptr, players[1]);
        ASSERT_EQ(resolve(token), Response::RespOk);
        ASSERT_NE(pendingId(), 0u);
        ASSERT_EQ(answerText(named.toStdString(), 1), Response::RespOk);
        EXPECT_EQ(players[1]->getLifeTotal(), hit ? before : before - 2) << top.toStdString();
    }
}

// The Choose step records the name, ClearNamedCard$ clears it again: undoing the resolve must still go through.
TEST_F(T8361ServerTest, PetraSphinxResolveCanBeUndone)
{
    startGame();
    Server_Card *sphinx = put(players[0], "Test Sphinx");
    ASSERT_NE(sphinx, nullptr);
    const QString noteBefore = sphinx->getAnnotation();
    Server_Card *token = activate(sphinx);
    ASSERT_NE(token, nullptr);
    aim(token, nullptr, players[1]);
    ASSERT_EQ(resolve(token), Response::RespOk);
    ASSERT_EQ(answerText("Test Bear", 1), Response::RespOk);
    EXPECT_TRUE(sphinx->getChosenName().isEmpty());

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_TRUE(sphinx->getChosenName().isEmpty());
    EXPECT_EQ(sphinx->getAnnotation(), noteBefore);
}

TEST_F(T8361ServerTest, VexingArcanixResolveCanBeUndone)
{
    startGame();
    Server_Card *arcanix = put(players[0], "Test Arcanix");
    ASSERT_NE(arcanix, nullptr);
    const QList<Server_Card *> library = zone(players[1], ZoneNames::DECK)->getCards();
    ASSERT_FALSE(library.isEmpty());
    const QString top = library.first()->getName();
    const QString named =
        top == QStringLiteral("Test Bear") ? QStringLiteral("Test Namer") : QStringLiteral("Test Bear");
    const int life = players[1]->getLifeTotal();
    const int libraryBefore = int(zone(players[1], ZoneNames::DECK)->getCards().size());
    const QString noteBefore = arcanix->getAnnotation();
    Server_Card *token = activate(arcanix);
    ASSERT_NE(token, nullptr);
    aim(token, nullptr, players[1]);
    ASSERT_EQ(resolve(token), Response::RespOk);
    ASSERT_EQ(answerText(named.toStdString(), 1), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life - 2);

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_TRUE(arcanix->getChosenName().isEmpty());
    EXPECT_EQ(arcanix->getAnnotation(), noteBefore);
    EXPECT_EQ(players[1]->getLifeTotal(), life);
    EXPECT_EQ(int(zone(players[1], ZoneNames::DECK)->getCards().size()), libraryBefore);
}

} // namespace
