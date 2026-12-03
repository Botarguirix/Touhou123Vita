// @category Touhou123Vita.Analysis
// Pone nombre a funciones del juego (soku_names.tsv, de tools/soku_names.py) y escribe el pseudocódigo de
// una lista de funciones. Todo va a artifacts/ (contenido comercial: no se sube a git).
// Argumentos: <names.tsv> <addresses.txt> <outdir> <sha256>
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.nio.file.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class NameAndDecompile extends GhidraScript {
    public void run() throws Exception {
        String[] a = getScriptArgs();
        if (a.length != 4 || !a[3].equalsIgnoreCase(currentProgram.getExecutableSHA256()))
            throw new IllegalStateException("Reference hash mismatch");
        Path out = Paths.get(a[2]);
        Files.createDirectories(out);
        Map<Long, String> names = new TreeMap<>();
        for (String line : Files.readAllLines(Paths.get(a[0]), StandardCharsets.UTF_8)) {
            String[] c = line.split("\t");
            if (c.length < 2 || c[0].equals("address")) continue;
            names.put(Long.parseLong(c[0], 16), c[1].replace("::", "__").replaceAll("[^A-Za-z0-9_~]", "_"));
        }
        int renamed = 0, created = 0;
        for (Map.Entry<Long, String> e : names.entrySet()) {
            Address ad = toAddr(e.getKey());
            Function f = getFunctionAt(ad);
            if (f == null) { f = createFunction(ad, null); if (f != null) created++; }
            if (f != null) { f.setName(e.getValue(), SourceType.IMPORTED); renamed++; }
        }
        println("nombres aplicados: " + renamed + ", funciones creadas: " + created);
        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        int done = 0, failed = 0;
        StringBuilder index = new StringBuilder("address\tname\tstatus\n");
        for (String line : Files.readAllLines(Paths.get(a[1]), StandardCharsets.UTF_8)) {
            line = line.trim();
            if (line.isEmpty() || line.startsWith("#")) continue;
            long addr = Long.parseLong(line.replace("0x", ""), 16);
            Function f = getFunctionAt(toAddr(addr));
            if (f == null) f = createFunction(toAddr(addr), null);
            if (f == null) { index.append(String.format("%08x\t?\tsin funcion\n", addr)); failed++; continue; }
            DecompileResults r = di.decompileFunction(f, 300, monitor);
            if (r == null || !r.decompileCompleted()) { index.append(String.format("%08x\t%s\tfallo\n", addr, f.getName())); failed++; continue; }
            Files.write(out.resolve(String.format("%08x_%s.c", addr, f.getName().replaceAll("[^A-Za-z0-9_]", "_"))),
                r.getDecompiledFunction().getC().getBytes(StandardCharsets.UTF_8));
            index.append(String.format("%08x\t%s\tok\n", addr, f.getName()));
            done++;
        }
        Files.write(out.resolve("INDEX.tsv"), index.toString().getBytes(StandardCharsets.UTF_8));
        println("pseudocodigo escrito: " + done + ", fallos: " + failed);
    }
}
