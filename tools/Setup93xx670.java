// Pre-analysis setup for the 93xx CPU2 (68020) V6.7.0 EPROM image: bank 1 (1H/1L) loaded at 0
import ghidra.app.script.GhidraScript;
import java.io.FileInputStream;
public class Setup93xx670 extends GhidraScript {
  public void run() throws Exception {
    var mem = currentProgram.getMemory();
    String bank2 = getScriptArgs()[0];
    try (var in = new FileInputStream(bank2)) {
      mem.createInitializedBlock("bank2", toAddr(0x100000), in, 0x80000, monitor, false);
    }
    mem.createUninitializedBlock("psram", toAddr(0x400000), 0x200000, false).setWrite(true);
    var io = mem.createUninitializedBlock("IO_00600000", toAddr(0x600000), 0x04000000L - 0x600000, false);
    io.setWrite(true); io.setVolatile(true);
    // exception vectors 2..255 point at handlers
    for (int v = 1; v < 256; v++) {
      long a = mem.getInt(toAddr(v * 4)) & 0xffffffffL;
      if (a >= 0x100 && a < 0x100000 && getFunctionAt(toAddr(a)) == null) {
        createFunction(toAddr(a), v == 1 ? "_reset" : String.format("vec%02x_%x", v, a));
        addEntryPoint(toAddr(a));
      }
      createDWord(toAddr(v * 4));
    }
  }
}
