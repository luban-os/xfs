// The plugin: one image for every system that joins the files it knows.
import std;
import luban.xfs.data;
import openkal.plugin;

constinit openkal::plugin::provides<luban::xfs::merging::Merging, luban::xfs::data::Data> data;
