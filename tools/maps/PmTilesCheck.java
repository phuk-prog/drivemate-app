package com.drivemate.app.map;

import java.io.*;
import java.nio.*;
import java.util.*;
import java.util.zip.GZIPOutputStream;

/** Executable archive-contract tests, without Android or a third-party test framework. */
public class PmTilesCheck {
    static void check(boolean ok) { if(!ok) throw new AssertionError(); }
    static void rejects(byte[] bytes) throws Exception {
        try { open(bytes).tile(0,0,0); throw new AssertionError("Damaged archive accepted"); }
        catch(IOException expected) { }
    }
    static PmTilesReader open(byte[] b) throws IOException {
        return PmTilesReader.open(new PmTilesReader.Source() {
            public long size(){return b.length;}
            public byte[] read(long at,int n) throws IOException {
                if(at<0||n<0||at>b.length||n>b.length-at) throw new IOException("bounds");
                return Arrays.copyOfRange(b,(int)at,(int)at+n);
            }
        });
    }
    static byte[] archive(boolean leaf,boolean gzip) throws IOException {
        byte[] tile={26,0};
        if(gzip) {
            ByteArrayOutputStream out=new ByteArrayOutputStream();
            try(GZIPOutputStream z=new GZIPOutputStream(out)){z.write(tile);} tile=out.toByteArray();
        }
        // count, tile-id delta, run, length, offset+1.
        byte[] dir={1,0,1,(byte)tile.length,1};
        byte[] root=leaf?new byte[]{1,0,0,5,1}:dir;
        byte[] result=new byte[127+root.length+(leaf?dir.length:0)+tile.length];
        System.arraycopy("PMTiles".getBytes(),0,result,0,7);result[7]=3;
        ByteBuffer h=ByteBuffer.wrap(result).order(ByteOrder.LITTLE_ENDIAN);
        h.putLong(8,127);h.putLong(16,root.length);
        h.putLong(24,132);h.putLong(32,0);
        h.putLong(40,132);h.putLong(48,leaf?5:0);
        h.putLong(56,leaf?137:132);h.putLong(64,tile.length);
        h.put(97,(byte)1);h.put(98,(byte)(gzip?2:1));h.put(99,(byte)1);
        h.putInt(102,-1800000000);h.putInt(106,-850000000);h.putInt(110,1800000000);h.putInt(114,850000000);
        System.arraycopy(root,0,result,127,5);if(leaf)System.arraycopy(dir,0,result,132,5);
        System.arraycopy(tile,0,result,leaf?137:132,tile.length);return result;
    }
    public static void main(String[] args) throws Exception {
        check(PmTilesReader.tileId(0,0,0)==0);
        check(PmTilesReader.tileId(1,0,0)==1);check(PmTilesReader.tileId(1,0,1)==2);
        check(PmTilesReader.tileId(1,1,1)==3);check(PmTilesReader.tileId(1,1,0)==4);
        check(PmTilesReader.tileId(12,3423,1763)==19078479);
        for(boolean leaf:new boolean[]{false,true}) for(boolean gzip:new boolean[]{false,true}) {
            var r=open(archive(leaf,gzip));check(Arrays.equals(r.tile(0,0,0),new byte[]{26,0}));check(r.tile(1,0,0)==null);
        }
        byte[] bad=archive(false,false);bad[7]=2;rejects(bad);
        bad=archive(false,false);bad[99]=2;rejects(bad);
        bad=archive(false,false);ByteBuffer.wrap(bad).order(ByteOrder.LITTLE_ENDIAN).putLong(56,Long.MAX_VALUE);rejects(bad);
        bad=archive(true,false);bad[131]=7;rejects(bad); // leaf pointer escapes its own section
        bad=archive(false,false);bad[131]=4;rejects(bad); // tile pointer escapes its own section
        try {PmTilesReader.readDirectory(new byte[]{1,0,1,1,0});throw new AssertionError();}catch(IOException expected){}
        try {PmTilesReader.readDirectory(new byte[]{1,0,1,1,(byte)255,(byte)255,(byte)255,(byte)255,(byte)255,(byte)255,(byte)255,(byte)255,(byte)255,2});throw new AssertionError();}catch(IOException expected){}
        for(int z=0;z<=5;z++) {
            Set<Long> ids=new HashSet<>();int n=1<<z;for(int y=0;y<n;y++)for(int x=0;x<n;x++)check(ids.add(PmTilesReader.tileId(z,x,y)));
        }
        if(args.length==2) {
            byte[] pm=java.nio.file.Files.readAllBytes(java.nio.file.Path.of(args[0]));
            byte[] mvt=java.nio.file.Files.readAllBytes(java.nio.file.Path.of(args[1]));
            check(Arrays.equals(open(pm).tile(14,8074,5452),mvt));
        }
        System.out.println("PMTiles: Hilbert IDs, root/leaf directories, gzip, truncation, invalid sections and real-tile readback passed");
    }
}
