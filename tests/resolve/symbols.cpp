#include "../Test.h"
#include "nvld/resolve/Reason.h"
#include "nvld/resolve/Symbol.h"
using namespace nvld;
struct Observer : SymbolObserver {
  size_t reads = 0, writes = 0;
  void readSymbol(std::string_view, const SymbolState &) override { ++reads; }
  void decided(std::string_view, const SymbolDecision &, const SymbolState &) override { ++writes; }
};
Definition definition(DefinitionKind kind, uint32_t owner = 0) {
  Definition d;
  d.kind = kind;
  d.source = {{owner}, 1};
  d.type = elf::object;
  return d;
}
void run() {
  NamePool names;
  Observer observer;
  SymbolTable symbols(names, &observer);
  auto id = symbols.intern("x");
  CHECK(id);
  CHECK(symbols.intern("x").value() == id.value());
  CHECK(!symbols.intern(""));
  CHECK(symbols.reference(id.value(), true, elf::object, 0));
  CHECK(symbols.get(id.value()).unresolvedStrong());
  auto weak = definition(DefinitionKind::Weak);
  CHECK(symbols.define(id.value(), weak).value());
  CHECK(!symbols.get(id.value()).unresolvedStrong());
  CHECK(!symbols.define(id.value(), definition(DefinitionKind::Weak, 1)).value());
  CHECK(symbols.get(id.value()).definition.source.object.index == 0);
  auto common = definition(DefinitionKind::Common, 2);
  common.commonSize = 8;
  common.commonAlignment = 4;
  CHECK(symbols.define(id.value(), common).value());
  common.commonSize = 4;
  common.commonAlignment = 32;
  CHECK(symbols.define(id.value(), common).value());
  CHECK(symbols.get(id.value()).definition.commonSize == 8);
  CHECK(symbols.get(id.value()).definition.commonAlignment == 32);
  CHECK(symbols.define(id.value(), definition(DefinitionKind::Strong, 3)).value());
  CHECK(!symbols.define(id.value(), weak).value());
  CHECK(!symbols.define(id.value(), definition(DefinitionKind::Strong, 4)));
  auto tls = symbols.intern("tls").value();
  auto td = definition(DefinitionKind::Strong);
  td.type = elf::tlsType;
  CHECK(symbols.define(tls, td));
  CHECK(!symbols.reference(tls, true, elf::object, 0));
  auto synthetic = symbols.intern("_end").value();
  Definition sd;
  sd.kind = DefinitionKind::Synthetic;
  sd.synthetic = "@image:end";
  CHECK(symbols.define(synthetic, sd));
  CHECK(!symbols.define(synthetic, definition(DefinitionKind::Weak)));
  auto pureWeak = symbols.intern("optional").value();
  CHECK(symbols.reference(pureWeak, false, elf::noType, 0));
  CHECK(!symbols.get(pureWeak).unresolvedStrong());
  CHECK(observer.reads >= observer.writes);
  auto stable = names.get(names.intern("stable").value());
  for (unsigned i = 0; i < 10000; ++i)
    CHECK(names.intern("name" + std::to_string(i)));
  CHECK(stable == "stable");
  ReasonGraph graph;
  Reason r;
  r.detail = "root";
  auto root = graph.append(r);
  CHECK(root);
  r.parent = root.value();
  auto child = graph.append(r);
  CHECK(child);
  CHECK(graph.chain(child.value()).value().size() == 2);
  CHECK(!graph.chain(child.value(), 1));
  r.parent = {999};
  CHECK(!graph.append(r));
}
TEST_MAIN(run())
