// t8-820: RepeatEach bodies that remember, imprint or reference the iteration object. Eye of Singularity runs; the
// other target cards stay refused with their reason until the server reads their per-pass memory.

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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

using namespace rules;

namespace
{

QStringList reasonsOfCard(const char *text)
{
    QStringList all;
    const CardScript script = CardScript::parse(QString::fromUtf8(text));
    for (const auto &face : script.faces) {
        const FaceSupport support = checkSupport(face);
        for (const AbilitySupport &a : support.abilities) {
            all += a.reasons;
        }
    }
    return all;
}

const char *kEyeOfSingularity =
    "Name:Eye of Singularity\n"
    "ManaCost:3 W\n"
    "Types:World Enchantment\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigRepeat | "
    "TriggerDescription$ When CARDNAME enters, destroy each permanent with the same name as another permanent, except "
    "for basic lands. They can't be regenerated.\n"
    "SVar:TrigRepeat:DB$ RepeatEach | RepeatCards$ Permanent.nonBasic | RepeatSubAbility$ DBRem | SubAbility$ "
    "DBDestroy\n"
    "SVar:DBRem:DB$ Bookkeeping | ImprintCards$ Valid Permanent.sharesNameWith Remembered+!IsRemembered\n"
    "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Card.IsImprinted | NoRegen$ True | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Permanent.nonBasic | TriggerZones$ "
    "Battlefield | Execute$ TrigDestroy | TriggerDescription$ Whenever a permanent other than a basic land enters, "
    "destroy all other permanents with that name. They can't be regenerated.\n"
    "SVar:TrigDestroy:DB$ DestroyAll | ValidCards$ Permanent.!TriggeredCard+sharesNameWith TriggeredCard | NoRegen$ "
    "True\n";

const char *kEzurisPredation =
    "Name:Ezuri's Predation\n"
    "ManaCost:5 G G G\n"
    "Types:Sorcery\n"
    "A:SP$ RepeatEach | RepeatCards$ Creature.OppCtrl | ChooseOrder$ True | UseImprinted$ True | RepeatSubAbility$ "
    "DBToken | ChangeZoneTable$ True | SpellDescription$ For each creature your opponents control, create a 4/4 green "
    "Phyrexian Beast creature token. Each of those Beasts fights a different one of those creatures.\n"
    "SVar:DBToken:DB$ Token | TokenScript$ g_4_4_phyrexian_beast | TokenOwner$ You | RememberTokens$ True | "
    "SubAbility$ DBFight\n"
    "SVar:DBFight:DB$ Fight | Defined$ Imprinted & Remembered | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kFurygaleFlocking =
    "Name:Furygale Flocking\n"
    "ManaCost:8 R R\n"
    "Types:Sorcery\n"
    "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All | Description$ This spell "
    "costs {1} less to cast for each instant and sorcery card in your graveyard.\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBToken | ChangeZoneTable$ True | "
    "SpellDescription$ For each opponent, create two 3/3 blue and red Elemental creature tokens with flying that "
    "attack that opponent this turn if able. They gain haste until end of turn.\n"
    "SVar:DBToken:DB$ Token | TokenScript$ ur_3_3_elemental_flying | TokenAmount$ 2 | TokenOwner$ You | "
    "RememberTokens$ True | PumpKeywords$ Haste | PumpDuration$ EOT | SubAbility$ DBEff\n"
    "SVar:DBEff:DB$ Effect | RememberObjects$ Remembered | ExileOnMoved$ Battlefield | StaticAbilities$ MustAttack | "
    "SubAbility$ DBCleanup\n"
    "SVar:MustAttack:Mode$ MustAttack | ValidCreature$ Card.IsRemembered | MustAttack$ RememberedPlayer | Description$ "
    "This creature attacks its designated player this turn if able.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$ValidGraveyard Instant.YouOwn,Sorcery.YouOwn\n";

const char *kHeroism =
    "Name:Heroism\n"
    "ManaCost:2 W\n"
    "Types:Enchantment\n"
    "A:AB$ RepeatEach | Cost$ Sac<1/Creature.White/White Creature> | RepeatCards$ Creature.attacking+Red | "
    "UseImprinted$ True | RepeatSubAbility$ DBNote | SubAbility$ DBEffect | SpellDescription$ For each attacking red "
    "creature, prevent all combat damage that would be dealt by that creature this turn unless its controller pays "
    "{2}{R}.\n"
    "SVar:DBNote:DB$ Bookkeeping | RememberObjects$ Imprinted | UnlessCost$ 2 R | UnlessPayer$ ImprintedController | "
    "ShowCurrentCard$ Imprinted\n"
    "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPrevent | RememberObjects$ Remembered | ForgetOnMoved$ "
    "Battlefield | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:RPrevent:Event$ DamageDone | Prevent$ True | IsCombat$ True | ValidSource$ Card.IsRemembered | Description$ "
    "Prevent all combat damage that would be dealt by that creature.\n";

const char *kSelectiveObliteration =
    "Name:Selective Obliteration\n"
    "ManaCost:3 C C\n"
    "Types:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChooseColor | SubAbility$ ExileAll | "
    "SpellDescription$ Each player chooses a color.\n"
    "SVar:DBChooseColor:DB$ ChooseColor | Defined$ Remembered | AILogic$ MostProminentComputerControls | SubAbility$ "
    "FilterForExile\n"
    "SVar:FilterForExile:DB$ Bookkeeping | RememberObjects$ Valid "
    "Permanent.RememberedPlayerCtrl+MonoColor+ChosenColor\n"
    "SVar:ExileAll:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ "
    "Card.nonColorless+!IsRemembered | SubAbility$ DBCleanup | SpellDescription$ Then exile each permanent unless it's "
    "colorless or it's only the color its controller chose.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kWintersChill =
    "Name:Winter's Chill\n"
    "ManaCost:X U\n"
    "Types:Instant\n"
    "Text:Cast CARDNAME only during combat before blockers are declared.\\r\\nX can't be greater than the number of "
    "snow lands you control.\\r\\n\n"
    "A:SP$ RepeatEach | XMax$ Snow | TargetMin$ X | TargetMax$ X | ValidTgts$ Creature.attacking | TgtPrompt$ Select X "
    "target attacking creatures | ActivationPhases$ BeginCombat->Declare Attackers | IsCurse$ True | DefinedCards$ "
    "Targeted | RepeatSubAbility$ DBChoose | StackDescription$ SpellDescription | SpellDescription$ Choose X target "
    "attacking creatures. For each of those creatures, its controller may pay {1} or {2}. If that player doesn't, "
    "destroy that creature at end of combat. If that player pays only {1}, prevent all combat damage that would be "
    "dealt to and dealt by that creature this combat.\n"
    "SVar:DBChoose:DB$ GenericChoice | Defined$ RememberedController | Choices$ Pay2,Pay1 | AILogic$ PayUnlessCost | "
    "SubAbility$ DBDelayTrigger\n"
    "SVar:Pay2:DB$ Cleanup | ClearRemembered$ True | UnlessCost$ 2 | UnlessPayer$ RememberedController | "
    "UnlessSwitched$ True | SpellDescription$ You may pay {2}. If you do, ignore CARDNAME's effect for this creature. "
    "| ShowCurrentCard$ Remembered\n"
    "SVar:Pay1:DB$ Pump | Defined$ Remembered | KW$ Prevent all combat damage that would be dealt to and dealt by "
    "CARDNAME. | Duration$ UntilEndOfCombat | UnlessCost$ 1 | UnlessPayer$ RememberedController | UnlessSwitched$ True "
    "| UnlessResolveSubs$ WhenPaid | SubAbility$ DBCleanup | ShowCurrentCard$ Remembered | SpellDescription$ You may "
    "pay {1}. If you do, prevent all combat damage that would be dealt to and dealt by this creature this combat.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:DBDelayTrigger:DB$ DelayedTrigger | ConditionDefined$ Remembered | ConditionPresent$ Creature | "
    "ConditionCompare$ GE1 | RememberObjects$ Remembered | Mode$ Phase | Phase$ EndCombat | Execute$ TrigDestroy | "
    "TriggerDescription$ Destroy that creature at end of combat.\n"
    "SVar:TrigDestroy:DB$ Destroy | Defined$ DelayTriggerRememberedLKI\n"
    "SVar:X:Count$xPaid\n"
    "SVar:Snow:Count$Valid Land.Snow+YouCtrl\n";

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
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
    {"forest", "Name:Test Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
    // Eye of Singularity's ETB body as a spell: each pass imprints the permanents sharing a name with the pass's card.
    {"sweep", "Name:Test Twin Sweep\nManaCost:W\nTypes:Sorcery\n"
              "A:SP$ RepeatEach | RepeatCards$ Permanent.nonBasic | RepeatSubAbility$ DBRem | SubAbility$ DBDestroy\n"
              "SVar:DBRem:DB$ Bookkeeping | ImprintCards$ Valid Permanent.sharesNameWith Remembered+!IsRemembered\n"
              "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Card.IsImprinted | NoRegen$ True | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Ogre", "main");
    deck.addCard("Test Forest", "main");
    deck.addCard("Test Forest", "main");
    deck.addCard("Test Twin Sweep", "main");
    return deck.writeToString_Native().toStdString();
}

class RepeatBodyGameT8820 : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
};

} // namespace

TEST(RepeatBodyRememberedT8820, EyeOfSingularity)
{
    const QStringList r = reasonsOfCard(kEyeOfSingularity);
    EXPECT_EQ(r.join(",").toStdString(), std::string());
}

// Supported since #3081 (the per-pass Fight partner).
TEST(RepeatBodyRememberedT8820, EzurisPredationIsSupported)
{
    EXPECT_FALSE(reasonsOfCard(kEzurisPredation).contains(QStringLiteral("repeat:Fight.Defined")));
}

// Still manual: the server does not run this body's per-pass memory read yet.
TEST(RepeatBodyRememberedT8820, FurygaleFlockingStaysManual)
{
    EXPECT_TRUE(reasonsOfCard(kFurygaleFlocking).contains(QStringLiteral("repeat:Effect.RememberObjects")));
}

// Still manual: the server does not run this body's per-pass memory read yet.
TEST(RepeatBodyRememberedT8820, HeroismStaysManual)
{
    EXPECT_TRUE(reasonsOfCard(kHeroism).contains(QStringLiteral("repeat:Bookkeeping.RememberObjects")));
}

// Still manual: the server does not run this body's per-pass memory read yet.
TEST(RepeatBodyRememberedT8820, SelectiveObliterationStaysManual)
{
    EXPECT_TRUE(reasonsOfCard(kSelectiveObliteration).contains(QStringLiteral("repeat:Bookkeeping.RememberObjects")));
}

// Still manual: the server does not run this body's per-pass memory read yet.
TEST(RepeatBodyRememberedT8820, WintersChillStaysManual)
{
    EXPECT_TRUE(reasonsOfCard(kWintersChill).contains(QStringLiteral("repeat:DelayedTrigger.RememberObjects")));
}

TEST_F(RepeatBodyGameT8820, PermanentsSharingANameWithAnotherAreDestroyedAndUndoRestoresThem)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[0], "Test Ogre");
    put(players[0], "Test Forest");
    put(players[1], "Test Forest");
    Server_Card *spell = put(players[0], "Test Twin Sweep", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    int bears = 0;
    int others = 0;
    for (Server_Player *each : players) {
        for (Server_Card *c : zone(each, ZoneNames::TABLE)->getCards()) {
            (c->getName() == QLatin1String("Test Bear") ? bears : others)++;
        }
    }
    EXPECT_EQ(bears, 0);
    EXPECT_EQ(others, 3) << "the lone Ogre and the two basic Forests stay";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    int back = 0;
    for (Server_Player *each : players) {
        for (Server_Card *c : zone(each, ZoneNames::TABLE)->getCards()) {
            back += c->getName() == QLatin1String("Test Bear");
        }
    }
    EXPECT_EQ(back, 3);
}

TEST_F(RepeatBodyGameT8820, AloneByNameNothingIsDestroyed)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Ogre");
    Server_Card *spell = put(players[0], "Test Twin Sweep", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
}
