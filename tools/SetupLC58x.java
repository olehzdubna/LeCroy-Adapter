// Pre-analysis setup for LC58x main image loaded at 0x40000
import ghidra.app.script.GhidraScript;
import java.math.BigInteger;
public class SetupLC58x extends GhidraScript {
  public void run() throws Exception {
    var min = currentProgram.getMinAddress(); var max = currentProgram.getMaxAddress();
    var ctx = currentProgram.getProgramContext();
    ctx.setValue(currentProgram.getRegister("r2"), min, max, BigInteger.valueOf(0x30b350L));
    ctx.setValue(currentProgram.getRegister("r13"), min, max, BigInteger.valueOf(0x349b10L));
    createFunction(toAddr(0x40000), "_start"); addEntryPoint(toAddr(0x40000));
    var mem = currentProgram.getMemory();
    mem.createUninitializedBlock("bss", toAddr(0x341b6c), 0x400000 - 0x341b6c, false).setWrite(true);
    for (long[] io : new long[][]{{0x34000000L, 0x01000000L}, {0x38000000L, 0x01000000L}}) {
      var b = mem.createUninitializedBlock(String.format("IO_%08x", io[0]), toAddr(io[0]), io[1], false);
      b.setWrite(true); b.setVolatile(true);
    }
  }
}
