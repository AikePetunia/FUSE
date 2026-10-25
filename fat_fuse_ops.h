#ifndef _FAT_FS_OPS_H
#define _FAT_FS_OPS_H

#include "fat_fs_tree.h"
#include "audit.h"
#include <fuse/fuse.h>

fat_volume fat_fuse_init(fat_volume vol);

int fat_fuse_fgetattr(const char *path, struct stat *stbuf,
                      struct fuse_file_info *fi);
int fat_fuse_getattr(const char *path, struct stat *stbuf);
int fat_fuse_open(const char *path, struct fuse_file_info *fi);
int fat_fuse_opendir(const char *path, struct fuse_file_info *fi);
int fat_fuse_mkdir(const char *path, mode_t mode);
int fat_fuse_mknod(const char *path, mode_t mode, dev_t dev);
int fat_fuse_read(const char *path, char *buf, size_t size, off_t offset,
                  struct fuse_file_info *fi);
int fat_fuse_readdir(const char *path, void *buf, fuse_fill_dir_t filler,
                     off_t offset, struct fuse_file_info *fi);
int fat_fuse_release(const char *path, struct fuse_file_info *fi);
int fat_fuse_releasedir(const char *path, struct fuse_file_info *fi);
int fat_fuse_rmdir(const char *path);
int fat_fuse_unlink(const char *path);
int fat_fuse_utime(const char *path, struct utimbuf *buf);
int fat_fuse_truncate(const char *path, off_t offset);
int fat_fuse_write(const char *path, const char *buf, size_t size, off_t offset,
                   struct fuse_file_info *fi);
int fat_fuse_rename(const char *oldpath, const char *newpath);
int fat_fuse_ioctl(const char *path, int cmd, void *arg,
                   struct fuse_file_info *fi, unsigned int flags, void *data);
audit_event_t audit_make_delete_event(int operationType, const char *path, const fat_file file, const fat_file parent);
void audit_set_username(audit_event_t *evento);
void audit_init(fat_volume vol);
fat_tree_node create_audit_dir(fat_table table, fat_tree tree, fat_tree_node root_node,  fat_file root_dir);
void create_events_bin(fat_table table, fat_tree_node audit_node, fat_tree tree, fat_file audit_dir);

#endif /* _FAT_FS_OPS_H */