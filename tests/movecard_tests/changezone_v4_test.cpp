/** @file changezone_v4_test.cpp
 *  @brief CHANGEZONE-V4: `Tapped$ True` and `Shuffle$ True` on targeted ChangeZone links, with the real Helping Hand
 * and Deglamer scripts: the tapped return, the owner's shuffle, undo of each, and the support check.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    // Q6b: a double-faced card, for a return that enters with its back face up.
    {"egg", "Name:Test Egg\nManaCost:1 G\nTypes:Creature Egg\nPT:0/2\nAlternateMode:DoubleFaced\nOracle:x\n"
            "\nALTERNATE\n\n"
            "Name:Test Hatcher\nTypes:Creature Beast\nPT:3/3\nOracle:y\n"},
    // Q6b: a battlefield pick remembers what it moved for the next link.
    {"rememberpick", "Name:Test Remember Pick\nManaCost:1 G\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature.YouCtrl | "
                     "Hidden$ True | Mandatory$ True | RememberChanged$ True | SubAbility$ DBReturn\n"
                     "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                     "Tapped$ True\n"},
    // Q6b: the top card of the library is exiled face down and remembered for the next link.
    {"topremember", "Name:Test Top Remember\nManaCost:B\nTypes:Sorcery\n"
                    "A:SP$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile | "
                    "ExileFaceDown$ True | RememberChanged$ True | SubAbility$ DBToHand\n"
                    "SVar:DBToHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand\n"},
    // Q6b: a remembered double-faced card returns from a graveyard transformed, with a counter, under the
    // caster's control (a stolen return).
    {"transformreturn", "Name:Test Transform Return\nManaCost:B\nTypes:Sorcery\n"
                        "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Graveyard | ValidTgts$ Creature | "
                        "RememberTargets$ True | SubAbility$ DBReturn\n"
                        "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | "
                        "Destination$ Battlefield | Transformed$ True | GainControl$ True | WithCountersType$ P1P1 | "
                        "WithCountersAmount$ 1\n"},
    // Q6b: a remembered card returns to the hand and is forgotten, so the link after it finds nothing.
    {"forgetreturn",
     "Name:Test Forget Return\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | Hidden$ True | "
     "Mandatory$ True | RememberChanged$ True | SubAbility$ DBToHand\n"
     "SVar:DBToHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand | "
     "ForgetChanged$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Hand | "
     "Destination$ Battlefield\n"},
    // Q6b: a remembered card is picked by ChooseFromDefined$ instead of by the whole exile.
    {"chooseremembered", "Name:Test Choose Remembered\nManaCost:B\nTypes:Sorcery\n"
                         "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
                         "Hidden$ True | Mandatory$ True | RememberChanged$ True | SubAbility$ DBChoose\n"
                         "SVar:DBChoose:DB$ ChangeZone | ChooseFromDefined$ Remembered | Origin$ Exile | "
                         "Destination$ Hand | Hidden$ True | Mandatory$ True\n"},
    // Q6b: ChooseFromDefined$ with AtRandom$ picks one of the remembered cards at random.
    {"randomremembered",
     "Name:Test Random Remembered\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
     "Hidden$ True | Mandatory$ True | ChangeNum$ 2 | RememberChanged$ True | SubAbility$ DBRandom\n"
     "SVar:DBRandom:DB$ ChangeZone | ChooseFromDefined$ Remembered | Origin$ Exile | "
     "Destination$ Hand | Hidden$ True | AtRandom$ True\n"},
    // Q6b: an activated ability imprints a remembered card on its source, then a link reads Defined$ Imprinted.
    {"imprinter", "Name:Test Imprinter\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | "
                  "Hidden$ True | Mandatory$ True | RememberChanged$ True | SubAbility$ DBImprint\n"
                  "SVar:DBImprint:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Graveyard | "
                  "Imprint$ True | SubAbility$ DBToHand\n"
                  "SVar:DBToHand:DB$ ChangeZone | Defined$ Imprinted | Origin$ Graveyard | Destination$ Hand\n"},
    // Q6b: a creature returns from a graveyard tapped and attacking, with a counter and remembered.
    {"graveattacker", "Name:Test Grave Attacker\nManaCost:2 B\nTypes:Sorcery\n"
                      "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn | "
                      "Tapped$ True | Attacking$ True | WithCountersType$ P1P1 | WithCountersAmount$ 1 | "
                      "RememberChanged$ True\n"},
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
    for (const char *name :
         {"Helping Hand", "Deglamer", "Test Bear", "Test Rock", "Test Egg", "Test Remember Pick", "Test Top Remember",
          "Test Transform Return", "Test Forget Return", "Test Choose Remembered", "Test Random Remembered",
          "Test Imprinter", "Test Grave Attacker"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneV4Test : public ::testing::Test
{
protected:
    QString helpingHand;
    QString deglamer;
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
        helpingHand = realScript(QStringLiteral("h/helping_hand.txt"));
        deglamer = realScript(QStringLiteral("d/deglamer.txt"));
        if (!helpingHand.isEmpty()) {
            server.library.addScript(QStringLiteral("helping_hand"), helpingHand);
        }
        if (!deglamer.isEmpty()) {
            server.library.addScript(QStringLiteral("deglamer"), deglamer);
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

    void startGame(int playerCount = 3)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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

    static Response::ResponseCode resolveWith(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// The reason of the refusal (or partial-resolve notice) in @p ges, for a failed expectation's message.
    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED ||
                    notice.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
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

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        return findIn(player, zoneName, name) != nullptr;
    }

    /// Every counter on @p card added up (one +1/+1 counter is 1).
    static int counterTotal(const Server_Card *card)
    {
        int total = 0;
        for (int amount : card->getCounters()) {
            total += amount;
        }
        return total;
    }

    /// Activates ability @p index of @p card and resolves the token it puts on the stack; @p ges keeps what was logged.
    Response::ResponseCode
    activateAndResolve(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        return resolveWith(player, player->getZones().value(ZoneNames::STACK)->getCards().last(), ges);
    }

    Response::ResponseCode combatStep(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Makes combat active: @p bear (already on the battlefield) is declared against @p defenderId and confirmed.
    void makeCombatActive(Server_Player *attacker, Server_Card *bear, int defenderId)
    {
        ASSERT_NE(bear, nullptr);
        game->setActivePhase(5); // DECLARE_ATTACKERS
        Command_DeclareAttacker decl;
        decl.set_card_id(bear->getId());
        decl.set_defender_player_id(defenderId);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attacker->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        ASSERT_EQ(combatStep(attacker, Command_ConfirmCombat::ATTACKERS), Response::RespOk);
        ASSERT_TRUE(game->getCombat().isActive());
    }
};

} // namespace

TEST_F(ChangeZoneV4Test, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // Tapped$ True on a targeted graveyard return and a Defined$ one.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
                                                    "ValidTgts$ Creature.YouOwn | Tapped$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                                    "ValidTgts$ Creature.YouOwn | Tapped$ False")),
              QStringList{});
    // Tapped$ True is only for the battlefield.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                                                       "ValidTgts$ Creature.YouOwn | Tapped$ True"))
                     .isEmpty());
    // Shuffle$ True into a library, from the battlefield or a graveyard.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Battlefield | Destination$ Library | "
                                                    "ValidTgts$ Artifact,Enchantment | Shuffle$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Library | "
                                                    "Shuffle$ True | Defined$ Self")),
              QStringList{});
    // Shuffle$ True anywhere else stays manual.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | "
                                                       "ValidTgts$ Creature | Shuffle$ True"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand | Destination$ Library | "
                                                       "Defined$ Self | Shuffle$ True"))
                     .isEmpty());
    // Q6b: remembering what a pick or the named top card moved.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
                                                    "ChangeType$ Creature.YouCtrl | Hidden$ True | "
                                                    "RememberChanged$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | "
                                                    "Destination$ Exile | ExileFaceDown$ True | "
                                                    "RememberChanged$ True")),
              QStringList{});
    // Q6b: a remembered card returns transformed from a graveyard, with counters.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Battlefield | "
                  "Transformed$ True | WithCountersType$ P1P1 | WithCountersAmount$ 1")),
              QStringList{});
    // Q6b: a graveyard return enters attacking with a counter and is remembered; the counter-bearing attacking form
    // of the card itself is read too.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature.YouOwn | "
                  "Tapped$ True | Attacking$ True | WithCountersType$ P1P1 | WithCountersAmount$ 1 | "
                  "RememberChanged$ True")),
              QStringList{});
    // Q6b: forgetting a remembered card as it returns, and picking among a Defined$ list.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Hand | ForgetChanged$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | ChooseFromDefined$ Remembered | Origin$ Exile | "
                                                    "Destination$ Hand | Hidden$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | ChooseFromDefined$ TriggeredCards | "
                                                    "Origin$ Graveyard | Destination$ Battlefield | Hidden$ True | "
                                                    "Mandatory$ True")),
              QStringList{});
    // The top third of the library is read since #3115.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | ChooseFromDefined$ TopThirdOfLibrary | "
                                                    "Origin$ Library | Destination$ Hand | Hidden$ True")),
              QStringList{});
    // Still manual: a ChooseFromDefined$ value the server can't read.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | ChooseFromDefined$ TopHalfOfLibrary | "
                                                       "Origin$ Library | Destination$ Hand | Hidden$ True"))
                     .isEmpty());
}

TEST_F(ChangeZoneV4Test, HelpingHandReturnsTheCardTappedAndUndoPutsItBack)
{
    startGame();
    if (helpingHand.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Player *p = players[0];
    Server_Card *bear = put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    const int bearId = bear->getId();
    ASSERT_EQ(castAt(p, QStringLiteral("Helping Hand"), bear), Response::RespOk);
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(p->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1) << "only the spell is left in the graveyard";
    Server_Card *back = nullptr;
    for (Server_Card *card : table->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            back = card;
        }
    }
    ASSERT_NE(back, nullptr) << "the bear returned to the battlefield";
    EXPECT_TRUE(back->getTapped()) << "Tapped$ True";
    (void)bearId;

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    bool inGraveyard = false;
    for (Server_Card *card : p->getZones().value(ZoneNames::GRAVE)->getCards()) {
        inGraveyard = inGraveyard || card->getName() == QLatin1String("Test Bear");
    }
    EXPECT_TRUE(inGraveyard);
    for (Server_Card *card : table->getCards()) {
        EXPECT_NE(card->getName(), QLatin1String("Test Bear"));
    }
}

TEST_F(ChangeZoneV4Test, DeglamerShufflesTheOwnersLibraryAndUndoRestoresTheOrder)
{
    startGame();
    if (deglamer.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    Server_Card *rock = put(players[1], QStringLiteral("Test Rock"), ZoneNames::TABLE); // the opponent's artifact
    ASSERT_NE(rock, nullptr);
    Server_CardZone *library = players[1]->getZones().value(ZoneNames::DECK);
    const QList<Server_Card *> order = library->getCards();
    const int before = order.size();
    const int draws = testRng.calls;
    ASSERT_EQ(castAt(players[0], QStringLiteral("Deglamer"), rock), Response::RespOk);
    EXPECT_EQ(library->getCards().size(), before + 1) << "the owner's library got the artifact";
    int rocks = 0;
    for (Server_Card *card : library->getCards()) {
        rocks += card->getName() == QLatin1String("Test Rock") ? 1 : 0;
    }
    EXPECT_GE(rocks, 1);
    EXPECT_GT(testRng.calls, draws) << "the owner's library was shuffled";
    // The Shuffle handler keeps the order it replaced (#1830), so the undo restores it and takes the artifact back out.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk) << "undo restores the order the shuffle replaced";
    EXPECT_EQ(library->getCards().size(), before) << "undo takes the artifact back out of the library";
    EXPECT_EQ(library->getCards(), order);
    EXPECT_NE(findIn(players[1], ZoneNames::TABLE, QStringLiteral("Test Rock")), nullptr);
}

// Q6b: RememberChanged / ForgetChanged / Imprint / AtRandom / Transformed / Attacking / ChooseFromDefined, the server
// side: what a link remembers feeds the next one, a random pick is kept on the spell, and a transformed return enters
// with its back face, its counters and under the caster's control.

TEST_F(ChangeZoneV4Test, RememberChangedBattlefieldPickFeedsTheNextLink)
{
    startGame();
    Server_Player *p = players[0];
    put(p, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *bear = findIn(p, ZoneNames::TABLE, QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(p, QStringLiteral("Test Remember Pick"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(p, spell), Response::RespOk);
    EXPECT_EQ(bear->getZone() ? bear->getZone()->getName() : QString(), QString(ZoneNames::TABLE))
        << "the remembered card was returned by the next link";
    EXPECT_TRUE(bear->getTapped()) << "the return link taps it";
}

TEST_F(ChangeZoneV4Test, RememberChangedTopOfLibraryExileFeedsTheNextLink)
{
    startGame();
    Server_Player *p = players[0];
    put(p, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *bear = findIn(p, ZoneNames::TABLE, QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    CardToMove top;
    top.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        p->moveCard(ges, p->getZones().value(ZoneNames::TABLE), {&top}, p->getZones().value(ZoneNames::DECK), 0, 0),
        Response::RespOk);
    Server_Card *spell = put(p, QStringLiteral("Test Top Remember"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(resolveWith(p, spell, resolved), Response::RespOk) << refusalOf(resolved).toStdString();
    ASSERT_NE(bear->getZone(), nullptr);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND))
        << "the remembered top card, exiled face down, was returned to the hand";
}

TEST_F(ChangeZoneV4Test, RememberedDoubleFacedCardReturnsTransformedWithACounterUnderYourControl)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *owner = players[1];
    put(owner, QStringLiteral("Test Egg"), ZoneNames::TABLE);
    Server_Card *egg = findIn(owner, ZoneNames::TABLE, QStringLiteral("Test Egg"));
    ASSERT_NE(egg, nullptr);
    Server_Card *spell = put(caster, QStringLiteral("Test Transform Return"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(caster, spell, egg), Response::RespOk);
    ASSERT_EQ(resolve(caster, spell), Response::RespOk);
    ASSERT_NE(egg->getZone(), nullptr);
    EXPECT_EQ(egg->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(qobject_cast<Server_Player *>(egg->getZone()->getPlayer()), caster)
        << "GainControl$ True: the returned card enters under the caster's control";
    EXPECT_EQ(egg->getActiveFace(), QStringLiteral("Test Hatcher")) << "Transformed$ True: the back face is up";
    EXPECT_EQ(counterTotal(egg), 1) << "WithCountersType$ P1P1";
    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_EQ(qobject_cast<Server_Player *>(egg->getZone()->getPlayer()), owner) << "undo returns it to its owner";
    EXPECT_TRUE(egg->getActiveFace().isEmpty()) << "undo puts the front face back";
    EXPECT_EQ(counterTotal(egg), 0);
}

TEST_F(ChangeZoneV4Test, ForgetChangedDropsTheReturnedCardFromTheRememberedSet)
{
    startGame();
    Server_Player *p = players[0];
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *bear = findIn(p, ZoneNames::GRAVE, QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(p, QStringLiteral("Test Forget Return"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(p, spell), Response::RespOk);
    ASSERT_NE(bear->getZone(), nullptr);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND)) << "the remembered card returned to the hand";
}

TEST_F(ChangeZoneV4Test, ChooseFromDefinedPicksAmongRememberedCards)
{
    startGame();
    Server_Player *p = players[0];
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *bear = findIn(p, ZoneNames::GRAVE, QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(p, QStringLiteral("Test Choose Remembered"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(resolveWith(p, spell, resolved), Response::RespOk) << refusalOf(resolved).toStdString();
    ASSERT_NE(bear->getZone(), nullptr);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND));
}

TEST_F(ChangeZoneV4Test, ChooseFromDefinedAtRandomPicksOneAndUndoRestoresIt)
{
    startGame();
    Server_Player *p = players[0];
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    QList<Server_Card *> bears;
    for (Server_Card *card : p->getZones().value(ZoneNames::GRAVE)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            bears.append(card);
        }
    }
    ASSERT_EQ(bears.size(), 2);
    Server_Card *spell = put(p, QStringLiteral("Test Random Remembered"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(resolveWith(p, spell, resolved), Response::RespOk) << refusalOf(resolved).toStdString();
    int inHand = 0;
    for (Server_Card *bear : bears) {
        inHand += bear->getZone() && bear->getZone()->getName() == QLatin1String(ZoneNames::HAND) ? 1 : 0;
    }
    EXPECT_EQ(inHand, 1) << "AtRandom$ picked exactly one of the remembered cards";
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    for (Server_Card *bear : bears) {
        ASSERT_NE(bear->getZone(), nullptr);
        EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE)) << "undo puts both back";
    }
}

TEST_F(ChangeZoneV4Test, ImprintOnARememberedMoveKeepsTheCardForDefinedImprinted)
{
    startGame();
    Server_Player *p = players[0];
    put(p, QStringLiteral("Test Imprinter"), ZoneNames::TABLE);
    Server_Card *imprinter = findIn(p, ZoneNames::TABLE, QStringLiteral("Test Imprinter"));
    ASSERT_NE(imprinter, nullptr);
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *bear = findIn(p, ZoneNames::GRAVE, QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    GameEventStorage activated;
    ASSERT_EQ(activateAndResolve(p, imprinter, 0, activated), Response::RespOk) << refusalOf(activated).toStdString();
    ASSERT_NE(bear->getZone(), nullptr);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND))
        << "Defined$ Imprinted found the card Imprint$ True kept on the source";
}

TEST_F(ChangeZoneV4Test, GraveyardReturnEntersAttackingWithACounter)
{
    startGame(2);
    Server_Player *p = players[0];
    put(p, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *attacker = findIn(p, ZoneNames::TABLE, QStringLiteral("Test Bear"));
    ASSERT_NE(attacker, nullptr);
    makeCombatActive(p, attacker, players[1]->getPlayerId());
    put(p, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    Server_Card *victim = findIn(p, ZoneNames::GRAVE, QStringLiteral("Test Bear"));
    ASSERT_NE(victim, nullptr);
    ASSERT_EQ(castAt(p, QStringLiteral("Test Grave Attacker"), victim), Response::RespOk);
    ASSERT_NE(victim->getZone(), nullptr);
    EXPECT_EQ(victim->getZone()->getName(), QString(ZoneNames::TABLE)) << "returned to the battlefield";
    EXPECT_TRUE(victim->getTapped());
    EXPECT_TRUE(victim->getAttacking());
    EXPECT_EQ(counterTotal(victim), 1);
    EXPECT_NE(game->getCombat().findAttack(0, victim->getId()), nullptr) << "it joined the combat";
}
