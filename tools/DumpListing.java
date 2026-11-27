// Dump disassembly listing per function (address, bytes, mnemonic, operands, refs)
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import java.io.*;
public class DumpListing extends GhidraScript {
  public void run() throws Exception {
    var listing = currentProgram.getListing();
    try (PrintWriter pw = new PrintWriter(new FileWriter(getScriptArgs()[0]))) {
      for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
        pw.println(";==== " + f.getName() + " @ " + f.getEntryPoint());
        for (Instruction in : listing.getInstructions(f.getBody(), true)) {
          StringBuilder sb = new StringBuilder();
          for (var r : in.getReferencesFrom()) sb.append(" ").append(r.getToAddress());
          pw.println(in.getAddress() + "  " + in.toString() + (sb.length() > 0 ? "   ;->" + sb : ""));
        }
      }
    }
  }
}
