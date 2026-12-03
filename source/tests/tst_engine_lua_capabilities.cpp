#include <QtTest/QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "commandrouter.h"
#include "luaengine.h"
#include "sessionstate.h"

namespace {

QString luaPath(const QString& path) {
    return QStringLiteral("[=[%1]=]").arg(QDir::fromNativeSeparators(path));
}

} // namespace

class EngineLuaCapabilitiesTest : public QObject {
    Q_OBJECT

private slots:
    void removesProcessBlockingAndNativeLoadingCapabilities() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        const QString source = QStringLiteral(
            "assert(os.execute == nil); "
            "assert(os.exit == nil); "
            "assert(io.popen == nil); "
            "assert(io.read == nil and io.lines == nil and io.input == nil and io.stdin == nil); "
            "assert(debug.debug == nil and debug.sethook == nil); "
            "assert(package.loadlib == nil and package.cpath == ''); "
            "assert(package.searchers[3] == nil and package.searchers[4] == nil); "
            "assert(type(require) == 'function'); "
            "package.preload.fixture_module = function() return {value=42} end; "
            "assert(require('fixture_module').value == 42); "
            "assert(type(io.open) == 'function'); "
            "assert(type(os.clock) == 'function' and type(os.time) == 'function')");

        QVERIFY2(engine.run(source, &error), qPrintable(error));
    }

    void preservesTrustedLocalLuaLoading() {
        QTemporaryDir temporary;
        QVERIFY(temporary.isValid());

        QFile module(temporary.filePath(QStringLiteral("fixture_file_module.lua")));
        QVERIFY(module.open(QIODevice::WriteOnly));
        QCOMPARE(module.write("return {value=73}\n"), qint64(18));
        module.close();

        QFile chunk(temporary.filePath(QStringLiteral("fixture_chunk.lua")));
        QVERIFY(chunk.open(QIODevice::WriteOnly));
        QCOMPARE(chunk.write("return 91\n"), qint64(10));
        chunk.close();

        const QString outputPath = temporary.filePath(QStringLiteral("output.txt"));
        const QString renamedPath = temporary.filePath(QStringLiteral("renamed.txt"));

        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        const QString source = QStringLiteral(
            "package.path=%1; "
            "assert(require('fixture_file_module').value == 73, 'lua searcher'); "
            "assert(package.searchpath('fixture_file_module', package.path) == %3, 'searchpath'); "
            "local loader=assert(loadfile(%2)); assert(loader() == 91, 'loadfile'); "
            "assert(dofile(%2) == 91, 'dofile'); "
            "local file=assert(io.open(%2, 'rb')); "
            "assert(file:read('*a') == 'return 91\\n', 'file handle'); file:close(); "
            "local previous=io.output(); local output=assert(io.output(%4)); "
            "output:write('retained'); output:close(); io.output(previous); "
            "assert(os.rename(%4, %5), 'rename'); assert(os.remove(%5), 'remove')")
            .arg(luaPath(temporary.filePath(QStringLiteral("?.lua"))),
                 luaPath(chunk.fileName()),
                 luaPath(module.fileName()),
                 luaPath(outputPath),
                 luaPath(renamedPath));

        QVERIFY2(engine.run(source, &error), qPrintable(error));
        QVERIFY(!QFile::exists(outputPath));
        QVERIFY(!QFile::exists(renamedPath));
    }

    void boundsRetainedNativeStringAndSortCalls() {
        GrayEngine::CommandRouter router;
        GrayEngine::SessionState state;
        GrayEngine::LuaEngine engine(&router, &state);
        QString error;
        const QString source = QStringLiteral(R"lua(
assert(string.find('alpha', 'ph') == 3)
assert(string.find('a+b', 'a+b', 1, true) == 1)
assert(string.match('alpha', 'ph') == 'ph')
local iterator = string.gmatch('alpha alpha', 'alpha')
assert(iterator() == 'alpha' and iterator() == 'alpha')
local replaced, count = string.gsub('alpha', 'a', 'A')
assert(replaced == 'AlphA' and count == 2)
local values = {3, 1, 2}; table.sort(values)
assert(values[1] == 1 and values[3] == 3)
assert(debug.getupvalue == nil)
assert(debug.sethook == nil)
assert(debug.gethook == nil)
assert(debug.setupvalue == nil)
assert(debug.upvalueid == nil)
assert(debug.upvaluejoin == nil)

local function rejected(call)
    local ok, detail = pcall(call)
    assert(not ok and tostring(detail):find('native CPU safety limit', 1, true),
           tostring(detail))
end
rejected(function() return string.find('aaaa', 'a+') end)
rejected(function() return string.match('aaaa', 'a+') end)
rejected(function() return string.gmatch('aaaa', 'a+') end)
rejected(function() return string.gsub('aaaa', 'a+', 'b') end)
local oversized = setmetatable({}, {__len=function() return 100001 end})
rejected(function() table.sort(oversized) end)
)lua");

        QVERIFY2(engine.run(source, &error), qPrintable(error));
    }
};

QTEST_MAIN(EngineLuaCapabilitiesTest)
#include "tst_engine_lua_capabilities.moc"
