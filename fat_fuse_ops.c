/*
 * fat_fuse_ops.c
 *
 * FAT32 filesystem operations for FUSE (Filesystem in Userspace)
 */

#include "fat_fuse_ops.h"

#include "fat_file.h"
#include "fat_filename_util.h"
#include "fat_fs_tree.h"
#include "fat_util.h"
#include "fat_volume.h"
#include <alloca.h>
#include <errno.h>
#include <gmodule.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include "audit.h"
#include <time.h>
#include <pwd.h>

static uint32_t current_event_id = 0;

static void audit_log_write(audit_event_t *evento);

/* Loads directory children from the volume into in-memory tree.
 * Calls function fat_file_read_children which returns
 * a list of files inside a GList. The children were read from the directory
 * entries in the cluster of the directory. This function iterates over the
 * list of children and adds them to the file tree.
 * This operation should be performed only once per directory, the first time
 * readdir is called.
 */
static void fat_fuse_load_directory_children(fat_volume vol,
                                             fat_tree_node dir_node) {
    fat_file dir = fat_tree_get_file(dir_node);
    GList *children_list = fat_file_read_children(dir);

    DEBUG("Loading children for directory: %s", dir->filepath);
    DEBUG("  Found %d children", g_list_length(children_list));

    // Add children to tree. TODO handle duplicates
    for (GList *l = children_list; l != NULL; l = l->next) {
        fat_file child = (fat_file)l->data;
        DEBUG("  - Loading child: name='%s', filepath='%s', is_dir=%d",
              child->name, child->filepath, fat_file_is_directory(child));

        vol->file_tree =
            fat_tree_insert(vol->file_tree, dir_node, child);
    }
}

fat_volume fat_fuse_init(fat_volume vol) {
    // Initialize root directory (orphan directory without parent)
    fat_dir_entry root_entry =
        fat_file_init_direntry(true, strdup("/"), vol->root_dir_start_cluster);
    if (root_entry == NULL) {
        errno = ENOSPC;
        return NULL;
    }

    fat_file root_dir = calloc(1, sizeof(struct fat_file_s));
    if (root_dir == NULL) {
        free(root_entry);
        errno = ENOMEM;
        return NULL;
    }

    // Initialize root directory fields
    root_dir->filepath = strdup("/");
    root_dir->dentry = root_entry;
    root_dir->start_cluster = vol->root_dir_start_cluster;
    root_dir->table = vol->table;
    root_dir->dir.nentries = 0;
    root_dir->pos_in_parent = 0;
    root_dir->num_times_opened = 0;
    root_dir->children_read = 0;

    char *filename = build_filename(root_entry->base_name, root_entry->extension);
    if (filename == NULL) {
        free(root_entry);
        free(root_dir->filepath);
        free(root_dir);
        errno = ENOMEM;
        return NULL;
    }
    strncpy(root_dir->name, filename, MAX_FILENAME - 1);
    root_dir->name[MAX_FILENAME - 1] = '\0';
    free(filename);

    vol->file_tree = fat_tree_init();
    vol->file_tree = fat_tree_insert(vol->file_tree, NULL, root_dir);

    // Load the content of / to the tree
    fat_tree_node root_dir_node = fat_tree_node_search(vol->file_tree, "/");
    fat_fuse_load_directory_children(vol, root_dir_node);
    audit_init(vol);
    fat_file log_file = fat_tree_search(vol->file_tree, "/.audit/events.bin");
    if (log_file != NULL && log_file->dentry != NULL) {
        current_event_id = log_file->dentry->file_size / sizeof(audit_event_t);
    }
    fat_tree_print_preorder(vol->file_tree);

    return vol;
}

/* Get file attributes (file descriptor version) */
int fat_fuse_fgetattr(const char *path, struct stat *stbuf,
                      struct fuse_file_info *fi) {
    fat_file file = (fat_file)fat_tree_get_file((fat_tree_node)fi->fh);
    fat_file_to_stbuf(file, stbuf);
    return 0;
}

/* Load the entire hierarchy of parent directories in the in-memory tree.
 * IMPORTANT: Asumes the rood directory / has been already loaded
 */
static int fat_fuse_load_path(const char *path) {
    fat_volume vol = get_fat_volume();
    size_t len = strlen(path);
    char *prefix = calloc(len + 1, sizeof(char));
    for (size_t i = 1; i <= len; i++) {
        if (path[i] != '/')
            continue;
        if (path[i] == '\0')
            break; // End of path
        // We found a path delimiter /, we take everything up to there
        memcpy(prefix, path, i);
        prefix[i] = '\0';

        fat_tree_node dir_node = fat_tree_node_search(vol->file_tree, prefix);
        if (dir_node == NULL) {
            // This doesn't happen because the parent was added in the
            // previous iteration.
            DEBUG("Directory %s not found in tree\n", prefix);
            errno = ENOENT;
            return -errno;
        }
        fat_file dir = fat_tree_get_file(dir_node);
        if (!fat_file_is_directory(dir)) {
            DEBUG("Directory %s is not a directory\n", prefix);
            errno = ENOTDIR;
            return -errno;
        }
        if (dir->children_read != 1) {
            fat_fuse_load_directory_children(vol, dir_node);
        }
    }
    free(prefix);
    return 0;
}

/* Get file attributes (path version) */
int fat_fuse_getattr(const char *path, struct stat *stbuf) {
    fat_volume vol;
    fat_file file;

    vol = get_fat_volume();

    // Check all parent directories in path are loaded in the tree
    fat_fuse_load_path(path);

    file = fat_tree_search(vol->file_tree, path);
    if (file == NULL) {
        errno = ENOENT;
        return -errno;
    }
    fat_file_to_stbuf(file, stbuf);
    return 0;
}

/* Open a file */
int fat_fuse_open(const char *path, struct fuse_file_info *fi) {
    fat_volume vol;
    fat_tree_node file_node;
    fat_file file;

    vol = get_fat_volume();
    file_node = fat_tree_node_search(vol->file_tree, path);
    if (!file_node)
        return -errno;
    file = fat_tree_get_file(file_node);
    if (fat_file_is_directory(file))
        return -EISDIR;
    fat_tree_inc_num_times_opened(file_node);
    fi->fh = (uintptr_t)file_node;
    return 0;
}

/* Open a directory */
int fat_fuse_opendir(const char *path, struct fuse_file_info *fi) {
    fat_volume vol = NULL;
    fat_tree_node file_node = NULL;
    fat_file file = NULL;

    vol = get_fat_volume();
    file_node = fat_tree_node_search(vol->file_tree, path);
    if (file_node == NULL) {
        return -errno;
    }
    file = fat_tree_get_file(file_node);
    if (!fat_file_is_directory(file)) {
        return -ENOTDIR;
    }
    fat_tree_inc_num_times_opened(file_node);
    fi->fh = (uintptr_t)file_node;
    return 0;
}

/* Add entries of a directory in @fi to @buf using @filler function. */
int fat_fuse_readdir(const char *path, void *buf, fuse_fill_dir_t filler,
                     off_t offset, struct fuse_file_info *fi) {
    fat_volume vol = get_fat_volume();
    errno = 0;
    fat_tree_node dir_node = (fat_tree_node)fi->fh;
    fat_file dir = fat_tree_get_file(dir_node);
    fat_file *children = NULL, *child = NULL;
    int error = 0;

    // Insert first two filenames (. and ..)
    if ((*filler)(buf, ".", NULL, 0) || (*filler)(buf, "..", NULL, 0)) {
        return -errno;
    }
    if (!fat_file_is_directory(dir)) {
        errno = ENOTDIR;
        return -errno;
    }
    if (dir->children_read != 1) {
        fat_fuse_load_directory_children(vol, dir_node);
        if (errno < 0) {
            return -errno;
        }
    }

    children = fat_tree_flatten_h_children(dir_node);
    child = children;

    DEBUG("Reading directory: %s", path);
    DEBUG("  Directory has %d entries", dir->dir.nentries);

    while (*child != NULL) {
        DEBUG("  - Entry: name='%s', filepath='%s', is_dir=%d, start_cluster=%u",
              (*child)->name,
              (*child)->filepath,
              fat_file_is_directory(*child),
              (*child)->start_cluster);

        if ((*child)->dentry) {
            DEBUG("    base_name='%.8s', extension='%.3s'",
                  (*child)->dentry->base_name,
                  (*child)->dentry->extension);
        }

        error = (*filler)(buf, (*child)->name, NULL, 0);
        if (error != 0) {
            return -errno;
        }
        child++;
    }
    return 0;
}

/* Read data from a file */
int fat_fuse_read(const char *path, char *buf, size_t size, off_t offset,
                  struct fuse_file_info *fi) {
    errno = 0;
    int bytes_read;
    fat_tree_node file_node = (fat_tree_node)fi->fh;
    fat_file file = fat_tree_get_file(file_node);
    fat_file parent = fat_tree_get_parent(file_node);

    bytes_read = fat_file_pread(file, buf, size, offset, parent);

    return bytes_read;
}

/* Write data from a file */
int fat_fuse_write(const char *path, const char *buf, size_t size, off_t offset,
                   struct fuse_file_info *fi) {
    fat_tree_node file_node = (fat_tree_node)fi->fh;
    fat_file file = fat_tree_get_file(file_node);
    fat_file parent = fat_tree_get_parent(file_node);

    if (size == 0)
        return 0; // Nothing to write
    if (offset > file->dentry->file_size)
        return -EOVERFLOW;

    int result = fat_file_pwrite(file, buf, size, offset, parent);

     if (result == 0) { // las "syscalls" de fuse dan 0 si fallan, pueden dar < 0 si pero me queda ver informe.md
         return result;
     }

    audit_event_t evento = {0};

    // Llenamos los datos generales
    evento.data.event_id = current_event_id++;
    evento.data.timestamp = time(NULL);
    evento.data.operation_type = OP_WRITE;
    
    // Obtenemos el nombre de usuario
    // getLogin() es quien ejecuto el fuse, el ->uid() es el autor de la operacion. 
    // (sigue siendo lo mismo, pero el autor es el que opera, no el q ejecuta.)
    // ponelo en la desicion de diseño de ultima si dejamos getLogin()
    audit_set_username(&evento);
    // Ruta, offset y tamaño
    strncpy(evento.data.filepath, path, sizeof(evento.data.filepath) - 1);
    evento.data.write_info.offset = offset;
    evento.data.write_info.size = size;

    uint32_t current_cluster = file->start_cluster;
    int idx = 0;

    while (current_cluster != 0 && current_cluster < 0x0FFFFFF8 && idx < MAX_WRITE_CLUSTERS) {
        evento.data.write_info.clusters[idx] = current_cluster;
        
        // Obtenemos el siguiente cluster de la tabla
        current_cluster = fat_table_read_cluster_value(file->table, current_cluster);
        idx++;
    }

    audit_log_write(&evento);

    return result;
}

/* Close a file */
int fat_fuse_release(const char *path, struct fuse_file_info *fi) {
    fat_tree_node file = (fat_tree_node)fi->fh;
    fat_tree_dec_num_times_opened(file);
    return 0;
}

/* Close a directory */
int fat_fuse_releasedir(const char *path, struct fuse_file_info *fi) {
    fat_tree_node file = (fat_tree_node)fi->fh;
    fat_tree_dec_num_times_opened(file);
    return 0;
}

int fat_fuse_mkdir(const char *path, mode_t mode) {
    errno = 0;
    fat_volume vol = NULL;
    fat_file parent = NULL, new_file = NULL;
    fat_tree_node parent_node = NULL;
    // The system has already checked the path does not exist. We get the parent
    vol = get_fat_volume();
    parent_node = fat_tree_node_search(vol->file_tree, dirname(strdup(path)));
    if (parent_node == NULL) {
        errno = ENOENT;
        return -errno;
    }
    parent = fat_tree_get_file(parent_node);
    if (!fat_file_is_directory(parent)) {
        fat_error("Error! Parent is not directory\n");
        errno = ENOTDIR;
        return -errno;
    }

    // init child
    new_file = fat_file_init(vol->table, true, strdup(path));
    if (errno != 0) {
        return -errno;
    }
    audit_event_t evento = {0};

    evento.data.event_id = current_event_id++;
    evento.data.timestamp = time(NULL);
    evento.data.operation_type = OP_MKDIR;
    evento.data.unlink_info.clusters[0] = new_file->start_cluster;
    evento.data.unlink_info.parent_dir_cluster = parent->start_cluster;
    strncpy(evento.data.filepath, path, sizeof(evento.data.filepath) - 1);
    audit_set_username(&evento);
    audit_log_write(&evento);

    // insert to directory tree representation
    vol->file_tree = fat_tree_insert(vol->file_tree, parent_node, new_file);
    // write file in parent's entry (disk)
    new_file->pos_in_parent = parent->dir.nentries;
    fat_file_add_child_direntry(parent, new_file->dentry, new_file->pos_in_parent);

    return -errno;
}

/* Creates a new file in @path. @mode and @dev are ignored. */
int fat_fuse_mknod(const char *path, mode_t mode, dev_t dev) {
    errno = 0;
    fat_volume vol;
    fat_file parent, new_file;
    fat_tree_node parent_node;

    // The system has already checked the path does not exist. We get the parent
    vol = get_fat_volume();
    parent_node = fat_tree_node_search(vol->file_tree, dirname(strdup(path)));
    if (parent_node == NULL) {
        errno = ENOENT;
        return -errno;
    }
    parent = fat_tree_get_file(parent_node);
    if (!fat_file_is_directory(parent)) {
        fat_error("Error! Parent is not directory\n");
        errno = ENOTDIR;
        return -errno;
    }
    new_file = fat_file_init(vol->table, false, strdup(path));
    if (errno < 0) {
        return -errno;
    }
    // insert to directory tree representation
    vol->file_tree = fat_tree_insert(vol->file_tree, parent_node, new_file);
    // Write dentry in parent cluster
    new_file->pos_in_parent = parent->dir.nentries;
    fat_file_add_child_direntry(parent, new_file->dentry, new_file->pos_in_parent);
    return -errno;
}

int fat_fuse_utime(const char *path, struct utimbuf *buf) {
    errno = 0;
    fat_file parent = NULL;
    fat_volume vol = get_fat_volume();
    fat_tree_node file_node = fat_tree_node_search(vol->file_tree, path);
    if (file_node == NULL || errno != 0) {
        errno = ENOENT;
        return -errno;
    }
    parent = fat_tree_get_parent(file_node);
    if (parent == NULL || errno != 0) {
        DEBUG("WARNING: Setting time for parent ignored");
        return 0; // We do nothing, no utime for parent
    }
    fat_utime(fat_tree_get_file(file_node), parent, buf);
    return -errno;
}

/* Shortens the file at the given offset.*/
int fat_fuse_truncate(const char *path, off_t offset) {
    errno = 0;
    fat_volume vol = get_fat_volume();
    fat_file file = NULL, parent = NULL;
    fat_tree_node file_node = fat_tree_node_search(vol->file_tree, path);
    if (file_node == NULL || errno != 0) {
        errno = ENOENT;
        return -errno;
    }
    file = fat_tree_get_file(file_node);
    if (fat_file_is_directory(file))
        return -EISDIR;

    parent = fat_tree_get_parent(file_node);
    fat_tree_inc_num_times_opened(file_node);
    fat_file_truncate(file, offset, parent);
    return -errno;
}

/* Removes a file, and it logs. */
int fat_fuse_unlink(const char *path) {
    errno = 0;
    fat_volume vol = get_fat_volume();
    fat_file file = NULL, parent = NULL;
    // Search file in tree to get parent.
    fat_tree_node file_node = fat_tree_node_search(vol->file_tree, path);
    if (file_node == NULL || errno != 0) {
        errno = ENOENT;
        return -errno;
    }

    file = fat_tree_get_file(file_node);
    if (fat_file_is_directory(file))
        return -EISDIR;
    parent = fat_tree_get_parent(file_node);

    audit_event_t evento = audit_make_delete_event(OP_UNLINK, path, file, parent);
    audit_log_write(&evento);

    // Set clusters free and remove entry from dir
    fat_file_unlink(file, parent);

    // Remove file from tree. This destroys the file struct
    vol->file_tree = fat_tree_delete(vol->file_tree, path);

    return -errno;
}


audit_event_t audit_make_delete_event(int operationType, const char *path, const fat_file file, const fat_file parent) {
    audit_event_t evento = {0};
    evento.data.event_id = current_event_id++;
    evento.data.timestamp = time(NULL);
    evento.data.operation_type = operationType;
    strncpy(evento.data.filepath, path, sizeof(evento.data.filepath) - 1);
    audit_set_username(&evento);

    uint32_t current_cluster = file->start_cluster;
    int idx = 0;
    while (current_cluster != 0 && current_cluster < 0x0FFFFFF8 && idx < MAX_WRITE_CLUSTERS) {
        evento.data.unlink_info.clusters[idx] = current_cluster;
        
        current_cluster = fat_table_read_cluster_value(file->table, current_cluster);
        idx++;
    }

    evento.data.unlink_info.file_size = file->dentry->file_size;
    evento.data.unlink_info.parent_dir_cluster = parent->start_cluster;
    return evento;
}

void audit_set_username(audit_event_t *evento) {
    uid_t user = fuse_get_context()->uid;
    struct passwd *pw = getpwuid(user); // "Retrieve the user database entry for the given user ID."

    if (pw != NULL){
       // old: strncpy(evento.data.username, user, sizeof(evento.data.username) - 1);
       strncpy(evento->data.username, pw->pw_name, sizeof(evento->data.username) - 1);
        evento->data.username[sizeof(evento->data.username) - 1] = '\0';
    } else {
       // old: strcpy(evento.data.username, "unknown");
       // Si no encuentra el usuario, se puede guardar el UID numérico como respaldo
        snprintf(evento->data.username, sizeof(evento->data.username), "%u", (unsigned int)user);
    }
}


/* Removes a directory. */
int fat_fuse_rmdir(const char *path) {
    errno = 0;
    fat_volume vol = get_fat_volume();
    fat_file file = NULL, parent = NULL;
    // Search file in tree to get parent.
    fat_tree_node file_node = fat_tree_node_search(vol->file_tree, path);
    if (file_node == NULL || errno != 0) {
        errno = ENOENT;
        return -errno;
    }
    file = fat_tree_get_file(file_node);
    if (!fat_file_is_directory(file))
        return -ENOTDIR;
    parent = fat_tree_get_parent(file_node);

    audit_event_t evento = audit_make_delete_event(OP_RMDIR, path, file, parent);
    audit_log_write(&evento);

    // Set clusters free and remove entry from dir
    fat_file_unlink(file, parent);

    // Remove file from tree. This destroys the file struct
    vol->file_tree = fat_tree_delete(vol->file_tree, path);
    return -errno;
}

/* Renames/moves a file or directory from @oldpath to @newpath. */
int fat_fuse_rename(const char *oldpath, const char *newpath) {
    errno = 0;
    fat_volume vol = get_fat_volume();
    fat_file file = NULL;
    fat_file old_parent_file = NULL, new_parent_file = NULL;
    fat_tree_node file_node, new_parent_node;

    // Validation: i) Does the source file exist?
    file_node = fat_tree_node_search(vol->file_tree, oldpath);
    if (file_node == NULL || errno != 0) {
        errno = ENOENT;
        return -errno;
    }
    file = fat_tree_get_file(file_node);

    // Validation: ii) Can't rename root directory
    if (strcmp(oldpath, "/") == 0) {
        errno = EINVAL;
        return -errno;
    }

    // Validation: iii) Get new parent directory and verify it exists
    char *new_parent_path = dirname(strdup(newpath));
    new_parent_node = fat_tree_node_search(vol->file_tree, new_parent_path);
    if (new_parent_node == NULL) {
        errno = ENOENT;
        return -errno;
    }
    new_parent_file = fat_tree_get_file(new_parent_node);
    if (!fat_file_is_directory(new_parent_file)) {
        errno = ENOTDIR;
        return -errno;
    }

    // Validation: iv) Check if destination already exists
    fat_tree_node dest_node = fat_tree_node_search(vol->file_tree, newpath);
    if (dest_node != NULL) {
        errno = EEXIST;
        return -errno;
    }

    // Validation: v) Get old parent file reference
    old_parent_file = fat_tree_get_parent(file_node);
    if (old_parent_file == NULL) {
        errno = ENOENT;
        return -errno;
    }

    // vi) Make a copy of the directory entry to mark as deleted
    fat_dir_entry old_dentry_copy = calloc(1, sizeof(struct fat_dir_entry_s));
    if (old_dentry_copy == NULL) {
        errno = ENOMEM;
        return -errno;
    }
    memcpy(old_dentry_copy, file->dentry, sizeof(struct fat_dir_entry_s));

    // Mark the old entry as deleted in the old parent's directory
    fat_file_remove_child_direntry(old_parent_file, old_dentry_copy, file->pos_in_parent);

    // Free the temporary copy
    free(old_dentry_copy);

    // vii) Update the original directory entry with new name
    char *new_filename_base = basename(strdup(newpath));
    split_filepath_to_filename(new_filename_base, file->dentry->base_name,
                               file->dentry->extension);
    char *new_filename = build_filename(file->dentry->base_name, file->dentry->extension);
    if (new_filename == NULL) {
        errno = ENOMEM;
        return -errno;
    }
    strncpy(file->name, new_filename, MAX_FILENAME - 1);
    file->name[MAX_FILENAME - 1] = '\0';
    free(new_filename);

    // Update the filepath
    free(file->filepath);
    file->filepath = strdup(newpath);

    // viii) Add the entry to the new parent directory (or same if just renaming)
    file->pos_in_parent = new_parent_file->dir.nentries;
    fat_file_add_child_direntry(new_parent_file, file->dentry, file->pos_in_parent);

    // ix) Update the tree: remove from old path and insert at new path
    vol->file_tree = fat_tree_delete(vol->file_tree, oldpath);
    vol->file_tree = fat_tree_insert(vol->file_tree, new_parent_node, file);

    return -errno;
}
// Carga o crea el directorio .audit y el archivo events.bin, sobrevive entre montajes y desmontajes
void audit_init(fat_volume vol) {
    fat_tree tree = vol->file_tree;
    fat_table table = vol->table;
    
    // carga el directorio raíz (/)
    fat_tree_node root_node = fat_tree_node_search(tree, "/");
    if (root_node == NULL) {
        fat_error("Error! Root (`/`) directory not in tree.\n");
        exit(1);
    }
    fat_file root_dir = fat_tree_get_file(root_node);

    // carga el directorio si `/` no fallo
    fat_tree_node audit_node = fat_tree_node_search(tree, "/.audit");

    // Si no existe /.audit, lo crea
    if (audit_node == NULL) {
        audit_node = create_audit_dir(table,  tree,  root_node, root_dir);
    } else {
        // si .audit existe, por persistencia se recupera el directorio y en consecuencia .bin del tree.
        fat_fuse_load_directory_children(vol, audit_node); 
        DEBUG("/.audit already exists, loaded from disk.");
    }

    fat_file audit_dir = fat_tree_get_file(audit_node);

    // carga el archivo event.bin si `/.audit` no fallo
    fat_tree_node events_node = fat_tree_node_search(tree, "/.audit/events.bin");

    if (events_node == NULL) {
        // si no existe el archivo /events.bin, lo crea
        create_events_bin(table, audit_node, tree, audit_dir);
    } else {
        /*
         el archivo .bin ya se recuperó, pero por el else del .audit. 
         este else se mantiene por debug, pero el .a 
         */
        DEBUG("/.audit/events.bin already exists, loaded from disk.");
    }
}

fat_tree_node create_audit_dir(fat_table table, fat_tree tree, fat_tree_node root_node,  fat_file root_dir) {
    fat_file audit_dir = fat_file_init(table, true, strdup("/.audit"));
    if (audit_dir == NULL) {
        fat_error("Error! Failed to init /.audit directory.\n");
        exit(1);
    }
    fat_tree_insert(tree, root_node, audit_dir);
    
    audit_dir->pos_in_parent = root_dir->dir.nentries;
    fat_file_add_child_direntry(root_dir, audit_dir->dentry, audit_dir->pos_in_parent);
    
    return fat_tree_node_search(tree, "/.audit");
}


void create_events_bin(fat_table table,  fat_tree_node audit_node, fat_tree tree, fat_file audit_dir) {
    fat_file events_file = fat_file_init(table, false, strdup("/.audit/events.bin"));
    if (events_file == NULL) {
        fat_error("Error! Failed to init /.audit/events.bin file.\n");
        exit(1);
    }
     fat_tree_insert(tree, audit_node, events_file);
    
    events_file->pos_in_parent = audit_dir->dir.nentries;
    fat_file_add_child_direntry(audit_dir, events_file->dentry, events_file->pos_in_parent);
    
    DEBUG("Created events bin /.audit/events.bin file.");
}

/* 
 * ioctl() es una syscall que permite las aplicaciones del espacio de usuario enviar device-specific commands hacia los drivers del kernel
 * https://media.licdn.com/dms/image/v2/D4D22AQEe138ujbwcHA/feedshare-shrink_800/B4DZ_Imu_FKMAg-/0/1785777025283?e=2147483647&v=beta&t=MLIKDK1QrQME7S4Fq0C_M15mfDqtz5MaqdNfrZxGcE8
 * 
 * iotcl() es bastante poderoso, pues es un puente de comunicacion entre el espacio de usuario y el espacio de kernel, 
 * permitienod a aplplicaciones controla el hardware a treves de los drivers de linux.
 */
int fat_fuse_ioctl(const char *path, int cmd, void *arg,
                   struct fuse_file_info *fi, unsigned int flags, void *data) {
    
    (void)path;
    (void)arg;
    (void)fi;
    (void)flags;

    if (cmd == FAT_IOCTL_RESTORE) {
        char *target_path = (char *)data;
        DEBUG("ioctl: Peticion para restaurar recibida. Path: %s", target_path);
        
        // TODO: Lógica de recuperación (Parte 5)
        /* common macros
        _IO(type, nr) // simple command. No ada

        _IOR(type, nr, data_type) // Read data from the device

        _IOW(type, nr, data_type) // write data to device

        _IOWR(type, nr, data_type) // read & write data
        */
        return 0; // Retorna 0 indicando éxito
    }
    
    return -ENOTTY;
}

void audit_log_write(audit_event_t *evento) {
    // 1. Obtener el volumen montado actualmente
    fat_volume vol = get_fat_volume();

    // 2. Buscar el archivo events.bin y su directorio padre en el árbol
    fat_file log_file = fat_tree_search(vol->file_tree, "/.audit/events.bin");
    fat_file parent_file = fat_tree_search(vol->file_tree, "/.audit");

    // Verificación de seguridad por si alguien borró la carpeta
    if (log_file == NULL || parent_file == NULL) {
        DEBUG("Error: No se encontró events.bin o la carpeta /.audit");
        return;
    }

    // 3. Calcular el offset para hacer un "append" (adjuntar al final)
    // El offset es literalmente el tamaño actual del archivo. Si pesa 1024 bytes, 
    // queremos empezar a escribir a partir del byte 1024.
    off_t offset = log_file->dentry->file_size;

    ssize_t bytes_escritos = fat_file_pwrite(
        log_file, 
        evento,
        sizeof(audit_event_t),
        offset, 
        parent_file
    );

    if (bytes_escritos != sizeof(audit_event_t)) {
        DEBUG("Error: No se pudo escribir el evento completo. Se escribieron %zd bytes", bytes_escritos);
    }
}