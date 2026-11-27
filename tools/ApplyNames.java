// Apply merged function names/comments and add parallel acq-board memory blocks
import ghidra.app.script.GhidraScript;
import ghidra.program.model.symbol.SourceType;
import ghidra.program.model.listing.CodeUnit;
import java.io.*;
public class ApplyNames extends GhidraScript {
  public void run() throws Exception {
    var mem = currentProgram.getMemory();
    long[][] blocks = {{0x23000000L, 0x00500000L}, {0x28000000L, 0x02000000L}};
    for (long[] b : blocks) {
      if (mem.getBlock(toAddr(b[0])) == null) {
        var blk = mem.createUninitializedBlock(String.format("IO_%08x", b[0]), toAddr(b[0]), b[1], false);
        blk.setWrite(true); blk.setVolatile(true);
      }
    }
    int ok = 0, made = 0;
    try (BufferedReader r = new BufferedReader(new FileReader(getScriptArgs()[0]))) {
      for (String line; (line = r.readLine()) != null; ) {
        String[] p = line.split(",", 3);
        var addr = toAddr(Long.parseLong(p[0], 16));
        var f = getFunctionAt(addr);
        if (f == null) { f = createFunction(addr, null); if (f == null) continue; made++; }
        f.setName(p[1], SourceType.USER_DEFINED);
        if (p.length > 2 && !p[2].isEmpty())
          currentProgram.getListing().setComment(addr, CodeUnit.PLATE_COMMENT, p[2].replaceAll("^\"|\"$", ""));
        ok++;
      }
    }
    println("renamed " + ok + " (created " + made + ")");
  }
}
