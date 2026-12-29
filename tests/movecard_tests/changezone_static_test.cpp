/** @file changezone_static_test.cpp
 *  @brief CHANGEZONE-STATIC: `StaticEffect$` on a ChangeZone: the support check (a permanent Animate-like SVar on a
 * move onto the battlefield, with the real Enduring Vitality script) and a targeted return that gives the card its
 * permanent type change, undone with the resolve.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"raise",
     "Name:Test Raise\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | "
     "Destination$ Battlefield | StaticEffect$ Animate\n"
     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Enchantment | RemoveCardTypes$ True\n"},
    {"hide", "Name:Test Hide\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | ValidTgts$ Instant.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | "
             "Destination$ Battlefield | FaceDown$ True | FaceDownPower$ 3 | FaceDownToughness$ 3 | "
             "FaceDownSetType$ Artifact & Creature\n"},
    {"hideplus", "Name:Test Hide Plus\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | "
                 "Destination$ Battlefield | FaceDown$ True | FaceDownPower$ 2 | FaceDownToughness$ 2 | "
                 "FaceDownSetType$ Artifact & Creature | StaticEffect$ Animate\n"
                 "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Enchantment\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"badraise",
     "Name:Test Bad Raise\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | Destination$ Hand | "
     "StaticEffect$ Animate\n"
     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Enchantment\n"},
    {"exileraise",
     "Name:Test Exile Raise\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | TgtZone$ Exile | Origin$ Exile | Destination$ Battlefield | "
     "StaticEffect$ Animate\n"
     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Enchantment\n"},
    {"big", "Name:Test Big\n"
            "ManaCost:1 B\n"
            "Types:Sorcery\n"
            "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | Destination$ "
            "Battlefield | StaticEffect$ Animate | StaticEffectCheckSVar$ X | StaticEffectSVarCompare$ GE6\n"
            "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Artifact\n"
            "SVar:X:Number$7\n"},
    {"small", "Name:Test Small\n"
              "ManaCost:1 B\n"
              "Types:Sorcery\n"
              "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | Destination$ "
              "Battlefield | StaticEffect$ Animate | StaticEffectCheckSVar$ X | StaticEffectSVarCompare$ GE6\n"
              "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Artifact\n"
              "SVar:X:Number$5\n"},
    {"lich", "Name:Test Lich\n"
             "ManaCost:1 B\n"
             "Types:Sorcery\n"
             "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | Destination$ "
             "Battlefield | StaticEffect$ Animate\n"
             "SVar:Animate:Mode$ Continuous | Affected$ Creature.IsRemembered | AddType$ Zombie\n"},
    {"supper", "Name:Test Supper\n"
               "ManaCost:1 B\n"
               "Types:Sorcery\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Graveyard | Origin$ Graveyard | Destination$ "
               "Battlefield | StaticEffect$ Animate\n"
               "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Artifact & Food | AddAbility$ "
               "FoodSac | AddTrigger$ Hit\n"
               "SVar:FoodSac:AB$ GainLife | Cost$ 2 T Sac<1/CARDNAME/this artifact> | Defined$ You | LifeAmount$ 3\n"
               "SVar:Hit:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
               "Execute$ Gain | TriggerZones$ Battlefield\n"
               "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // #2268: a StaticEffect$ on a move of the chosen, imprinted or remembered card (Drana, Ghouls' Night Out).
    {"chosenraise",
     "Name:Test Chosen Raise\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouOwn | ChoiceZone$ Graveyard | Mandatory$ True | "
     "SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Graveyard | Destination$ Battlefield | "
     "StaticEffect$ Animate\n"
     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Vampire\n"},
    {"imprintraise", "Name:Test Imprint Raise\nManaCost:1 B\nTypes:Artifact\n"
                     "A:AB$ ChooseCard | Cost$ T | Defined$ You | Choices$ Creature | ChoiceZone$ Graveyard | Mandatory$ True | "
                     "ImprintChosen$ True | SubAbility$ DBReturn\n"
                     "SVar:DBReturn:DB$ ChangeZone | Defined$ Imprinted | GainControl$ True | Origin$ Graveyard | "
                     "Destination$ Battlefield | StaticEffect$ Animate | SubAbility$ DBCleanup\n"
                     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Zombie | AddColor$ Black\n"
                     "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True | ClearImprinted$ True\n"},
    {"rememberraise",
     "Name:Test Remember Raise\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouOwn | ChoiceZone$ Graveyard | Mandatory$ True | "
     "RememberChosen$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Battlefield | "
     "StaticEffect$ Animate | SubAbility$ DBCleanup\n"
     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Spirit\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"rememberflicker",
     "Name:Test Remember Flicker\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouCtrl | Mandatory$ True | RememberChosen$ True | "
     "SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Battlefield | "
     "StaticEffect$ Animate\n"
     "SVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Spirit\n"},
};

/// The real script, read from the Forge cardsfolder (skipped when FORGE_CARDSFOLDER is not set).
QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Raise", "Test Bad Raise", "Test Bear", "Test Zombie", "Test Hide", "Test Bolt",
                             "Test Big", "Test Small", "Test Lich", "Test Supper", "Test Chosen Raise",
                             "Test Imprint Raise", "Test Remember Raise", "Test Hide Plus"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneStaticTest : public ::testing::Test
{
protected:
    QString enduring;
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        enduring = realScript(QStringLiteral("e/enduring_vitality.txt"));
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
        keepAllOpeningHands(game);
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

    static Response::ResponseCode
    arrowToPlayer(Server_Player *player, const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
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

    /// Casts @p spell (no target) and answers its card pick, if one is asked, with @p choice.
    Response::ResponseCode castPicking(Server_Player *caster, const QString &spell, const Server_Card *choice)
    {
        return resolvePicking(caster, put(caster, spell, ZoneNames::STACK), choice);
    }

    /// Activates the first ability of @p permanent and resolves it like castPicking.
    Response::ResponseCode activatePicking(Server_Player *caster, Server_Card *permanent, const Server_Card *choice)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(permanent->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage activated;
        EXPECT_EQ(caster->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
        return resolvePicking(caster, caster->getZones().value(ZoneNames::STACK)->getCards().last(), choice);
    }

    /// Resolves @p onStack and answers its card pick, if one is asked, with @p choice.
    Response::ResponseCode resolvePicking(Server_Player *caster, Server_Card *onStack, const Server_Card *choice)
    {
        Command_ResolveCard resolveCmd;
        resolveCmd.set_card_id(onStack->getId());
        ResponseContainer resolveRc(0);
        GameEventStorage resolved;
        const Response::ResponseCode code = caster->cmdResolveCard(resolveCmd, resolveRc, resolved);
        const PendingResolve *pending = game->getPendingResolve();
        if (code != Response::RespOk) {
            for (const auto *item : resolved.getGameEventList()) {
                if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                    ADD_FAILURE() << item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason();
                }
            }
        }
        if (code != Response::RespOk || !pending) {
            return code;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == choice->getId()) {
                Command_PromptResponse cmd;
                cmd.set_prompt_id(pending->promptId);
                cmd.add_option(unsigned(i));
                ResponseContainer rc(0);
                GameEventStorage ges;
                const Response::ResponseCode answered = caster->cmdPromptResponse(cmd, rc, ges);
                EXPECT_EQ(answered, Response::RespOk) << "answer";
                return answered;
            }
        }
        ADD_FAILURE() << "no option for " << choice->getName().toStdString();
        return Response::RespContextError;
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
};

} // namespace

TEST_F(ChangeZoneStaticTest, SupportCheck)
{
    using rules::checkSupport;
    const auto raise = server.library.find(QStringLiteral("Test Raise"));
    ASSERT_TRUE(raise);
    for (const rules::AbilitySupport &ability : checkSupport(raise.script->faces[raise.face]).abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
    }
    // A StaticEffect$ on a move that does not end on the battlefield stays manual.
    const auto bad = server.library.find(QStringLiteral("Test Bad Raise"));
    ASSERT_TRUE(bad);
    EXPECT_FALSE(checkSupport(bad.script->faces[bad.face]).abilities.first().supported);
    // So does one from exile: the server applies it only to a card leaving the battlefield or a graveyard.
    const auto exile = server.library.find(QStringLiteral("Test Exile Raise"));
    ASSERT_TRUE(exile);
    EXPECT_FALSE(checkSupport(exile.script->faces[exile.face]).abilities.first().supported);
    // The real Enduring cycle: the dies trigger's Defined$ TriggeredNewCardLKICopy return carries a StaticEffect$.
    if (enduring.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    server.library.addScript(QStringLiteral("enduring_vitality"), enduring);
    const auto real = server.library.find(QStringLiteral("Enduring Vitality"));
    ASSERT_TRUE(real);
    for (const rules::AbilitySupport &ability : checkSupport(real.script->faces[real.face]).abilities) {
        for (const QString &reason : ability.reasons) {
            EXPECT_FALSE(reason.contains(QLatin1String("StaticEffect"))) << reason.toStdString();
        }
    }
}

TEST_F(ChangeZoneStaticTest, TargetedInstantEntersFaceDownWithItsTypesAndUndoTakesItBack)
{
    startGame();
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::GRAVE);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(castAt(players[0], "Test Hide", bolt), Response::RespOk);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *entered = table->getCards().first();
    EXPECT_TRUE(entered->getFaceDown());
    EXPECT_EQ(entered->getPT(), QStringLiteral("3/3"));
    QStringList types{QStringLiteral("Creature")};
    EXPECT_TRUE(game->eotApplyTypes(players[0]->getPlayerId(), entered->getId(), types));
    EXPECT_TRUE(types.contains(QStringLiteral("Artifact")));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(table->getCards().isEmpty());
}

TEST_F(ChangeZoneStaticTest, OnlyTheFaceDownTypesEndWhenItIsTurnedFaceUp)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_EQ(castAt(p, QStringLiteral("Test Hide Plus"), bear), Response::RespOk);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *entered = table->getCards().first();
    ASSERT_TRUE(entered->getFaceDown());
    QStringList types{QStringLiteral("Creature")};
    EXPECT_TRUE(game->eotApplyTypes(p->getPlayerId(), entered->getId(), types));
    EXPECT_TRUE(types.contains(QStringLiteral("Artifact")));
    EXPECT_TRUE(types.contains(QStringLiteral("Enchantment")));

    Command_FlipCard flip;
    flip.set_zone(ZoneNames::TABLE);
    flip.set_card_id(entered->getId());
    flip.set_face_down(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdFlipCard(flip, rc, ges), Response::RespOk);
    types = QStringList{QStringLiteral("Creature")};
    EXPECT_TRUE(game->eotApplyTypes(p->getPlayerId(), entered->getId(), types));
    EXPECT_FALSE(types.contains(QStringLiteral("Artifact")));
    EXPECT_TRUE(types.contains(QStringLiteral("Enchantment")));
}

TEST_F(ChangeZoneStaticTest, ReturnedCardBecomesAnEnchantmentAndUndoTakesItBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castAt(p, QStringLiteral("Test Raise"), bear), Response::RespOk);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCard(bear->getId()), bear) << "the bear came back";
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    const EndOfTurnBuff &buff = game->getEotBuffs().first();
    EXPECT_EQ(buff.duration.kind, serverrules::Duration::Kind::Permanent);
    EXPECT_TRUE(buff.removeCardTypes);
    EXPECT_EQ(buff.addTypes, QStringList{QStringLiteral("Enchantment")});
    EXPECT_EQ(buff.targetCardId, bear->getId());
    EXPECT_EQ(buff.targetPlayerId, p->getPlayerId());
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(ChangeZoneStaticTest, CheckSVarGatesTheStaticEffect)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *first = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    // The graveyard keeps the newest card first, so both go in before anything else does (put() returns the oldest).
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *second = p->getZones().value(ZoneNames::GRAVE)->getCards().first();
    ASSERT_EQ(castAt(p, QStringLiteral("Test Small"), first), Response::RespOk);
    ASSERT_EQ(first->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "5 is not 6 or more";
    ASSERT_EQ(castAt(p, QStringLiteral("Test Big"), second), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().addTypes, QStringList{QStringLiteral("Artifact")});
}

TEST_F(ChangeZoneStaticTest, CreatureIsRememberedAppliesToTheReturnedCreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_EQ(castAt(p, QStringLiteral("Test Lich"), bear), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().addTypes, QStringList{QStringLiteral("Zombie")});
}

TEST_F(ChangeZoneStaticTest, GrantsAbilitiesAndTriggers)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_EQ(castAt(p, QStringLiteral("Test Supper"), bear), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().addAbilities, QStringList{QStringLiteral("FoodSac")});
    EXPECT_EQ(game->getEotBuffs().first().addTriggers, QStringList{QStringLiteral("Hit")});
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

/// #2268: the support check and the server agree on a StaticEffect$ for the chosen, imprinted or remembered card.
TEST_F(ChangeZoneStaticTest, NamedCardFormsAreSupportedOnlyFromAGraveyard)
{
    using rules::checkSupport;
    for (const char *name : {"Test Chosen Raise", "Test Imprint Raise", "Test Remember Raise"}) {
        const auto found = server.library.find(QString::fromLatin1(name));
        ASSERT_TRUE(found) << name;
        for (const rules::AbilitySupport &ability : checkSupport(found.script->faces[found.face]).abilities) {
            EXPECT_TRUE(ability.supported) << name << ": " << ability.reasons.join(',').toStdString();
        }
    }
    // From the battlefield the server does not apply it to a remembered card, so the check refuses it.
    const auto flicker = server.library.find(QStringLiteral("Test Remember Flicker"));
    ASSERT_TRUE(flicker);
    bool refused = false;
    for (const rules::AbilitySupport &ability : checkSupport(flicker.script->faces[flicker.face]).abilities) {
        refused = refused || (!ability.supported &&
                              ability.reasons.contains(QStringLiteral("param:ChangeZone.StaticEffect")));
    }
    EXPECT_TRUE(refused);
    // The real cards of this shape: no StaticEffect reason is left on them.
    for (const char *relative : {"d/drana_the_last_bloodchief.txt", "g/ghouls_night_out.txt"}) {
        const QString text = realScript(QString::fromLatin1(relative));
        if (text.isEmpty()) {
            GTEST_SKIP() << "set FORGE_CARDSFOLDER";
        }
        const rules::CardScript script = rules::CardScript::parse(text);
        for (const rules::AbilitySupport &each : checkSupport(script.faces.first()).abilities) {
            for (const QString &reason : each.reasons) {
                EXPECT_FALSE(reason.contains(QLatin1String("StaticEffect")))
                    << relative << ": " << reason.toStdString();
            }
        }
    }
}

TEST_F(ChangeZoneStaticTest, ChosenCardReturnsWithItsTypeAndUndoTakesItBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castPicking(p, QStringLiteral("Test Chosen Raise"), bear), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE)) << "the chosen bear came back";
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    const EndOfTurnBuff &buff = game->getEotBuffs().first();
    EXPECT_EQ(buff.duration.kind, serverrules::Duration::Kind::Permanent);
    EXPECT_EQ(buff.addTypes, QStringList{QStringLiteral("Vampire")});
    EXPECT_EQ(buff.targetCardId, bear->getId());
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(ChangeZoneStaticTest, ImprintedCardReturnsUnderTheCastersControlAsABlackZombie)
{
    startGame();
    Server_Card *theirs = put(players[1], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(theirs, nullptr);
    Server_Card *altar = enter(players[0], QStringLiteral("Test Imprint Raise"));
    ASSERT_NE(altar, nullptr);
    ASSERT_EQ(activatePicking(players[0], altar, theirs), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(theirs->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(theirs->getZone()->getPlayer(), players[0]) << "GainControl$ True";
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    const EndOfTurnBuff &buff = game->getEotBuffs().first();
    EXPECT_EQ(buff.addTypes, QStringList{QStringLiteral("Zombie")});
    EXPECT_EQ(buff.colors, QStringList{QStringLiteral("Black")});
    EXPECT_EQ(buff.targetCardId, theirs->getId());
    EXPECT_EQ(buff.targetPlayerId, players[0]->getPlayerId());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(theirs->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(theirs->getZone()->getPlayer(), players[1]) << "back in its owner's graveyard";
}

TEST_F(ChangeZoneStaticTest, RememberedCardReturnsWithItsType)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castPicking(p, QStringLiteral("Test Remember Raise"), bear), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().addTypes, QStringList{QStringLiteral("Spirit")});
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
}
