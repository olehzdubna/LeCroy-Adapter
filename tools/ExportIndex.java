// Export per-function index: callers, callees, strings, I/O refs (TSV)
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.data.StringDataInstance;
import java.io.*;
import java.util.*;
public class ExportIndex extends GhidraScript {
  public void run() throws Exception {
    String out = getScriptArgs()[0];
    var fm = currentProgram.getFunctionManager(); var listing = currentProgram.getListing();
    var mem = currentProgram.getMemory();
    try (PrintWriter pw = new PrintWriter(new FileWriter(out))) {
      pw.println("entry\tname\tsize\tcallers\tcallees\tio\tstrings");
      for (Function f : fm.getFunctions(true)) {
        Set<String> callers = new TreeSet<>(), callees = new TreeSet<>(), io = new TreeSet<>(), strs = new LinkedHashSet<>();
        for (Function c : f.getCallingFunctions(monitor)) callers.add(c.getEntryPoint().toString());
        for (Function c : f.getCalledFunctions(monitor)) callees.add(c.getEntryPoint().toString());
        for (Instruction in : listing.getInstructions(f.getBody(), true)) {
          for (Reference r : in.getReferencesFrom()) {
            var to = r.getToAddress(); var blk = mem.getBlock(to);
            if (blk == null) continue;
            if (blk.getName().startsWith("IO_")) {
              String t = r.getReferenceType().isWrite() ? "W" : r.getReferenceType().isRead() ? "R" : "?";
              io.add(to.toString() + ":" + t);
            } else {
              Data d = listing.getDataContaining(to);
              if (d != null && d.hasStringValue()) {
                String s = String.valueOf(d.getValue()).replaceAll("[\\t\\r\\n]", " ");
                if (s.length() > 60) s = s.substring(0, 60);
                strs.add(s);
              }
            }
          }
        }
        pw.println(f.getEntryPoint() + "\t" + f.getName() + "\t" + f.getBody().getNumAddresses() + "\t" +
          String.join(",", callers) + "\t" + String.join(",", callees) + "\t" + String.join(",", io) + "\t" + String.join(" | ", strs));
      }
    }
  }
}
